#include "ms/engine/ProjectPlayer.h"
#include "ms/engine/ParamRanges.h"
#include "ms/engine/PluginSandbox.h"

#include "BuiltInInstruments.h"
#include "DiskAudio.h"
#include "NoteExpression.h"
#include "DrummerInstrument.h"
#include "SamplerInstrument.h"
#include "SoundFontInstrument.h"

#include <ms/core/Paths.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/Interpolation.h>
#include <ms/dsp/MrAmp.h>
#include <ms/dsp/MrAutoPitch.h>
#include <ms/dsp/VocalRider.h>
#include <ms/model/Articulations.h>
#include <ms/model/AutomationClips.h>
#include <ms/model/Controls.h>
#include <ms/model/Editing.h>
#include <ms/model/Scales.h>
#include <ms/model/Tablature.h>
#include <ms/model/Routing.h>
#include <ms/model/Groove.h>

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstring>
#include <set>

namespace ms::engine
{
    namespace
    {
        std::string instrumentInsertProblem (const std::string& pluginPath)
        {
            const auto name = core::pathToUtf8 (core::pathFromUtf8 (pluginPath).stem());
            return name + " is an instrument. Mixer effect slots take effects only, so it is not playing; add it in the Rack instead.";
        }

        constexpr int midiBytesPerRuntime = 32768;   // dense chords, CCs and a panic fit without allocating (audit L2)
        constexpr double maxAudioFileSeconds = 30.0 * 60.0;
        constexpr double maxIrFileSeconds = 2.0;

        /** Reads a user cabinet WAV IR off the audio thread (F07, ADR-0159). */
        dsp::mrAmp::RawIr loadRawIrFile (juce::AudioFormatManager& formats, const std::string& utf8Path, bool& missingOut)
        {
            missingOut = false;
            dsp::mrAmp::RawIr out;
            if (utf8Path.empty())
                return out;
            const juce::File file (juce::String::fromUTF8 (utf8Path.c_str()));
            if (! file.existsAsFile())
            {
                missingOut = true;
                return out;
            }
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
            if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0 || reader->numChannels == 0)
            {
                missingOut = true;
                return out;
            }
            const auto maxFrames = static_cast<juce::int64> (std::ceil (maxIrFileSeconds * reader->sampleRate));
            const int frames = static_cast<int> (std::min<juce::int64> (reader->lengthInSamples, maxFrames));
            const int channels = static_cast<int> (std::min<unsigned int> (2u, reader->numChannels));
            juce::AudioBuffer<float> buf (channels, frames);
            if (! reader->read (&buf, 0, frames, 0, true, channels > 1))
            {
                missingOut = true;
                return out;
            }
            out.sampleRate = reader->sampleRate;
            out.left.assign (buf.getReadPointer (0), buf.getReadPointer (0) + frames);
            if (channels > 1)
                out.right.assign (buf.getReadPointer (1), buf.getReadPointer (1) + frames);
            return out;
        }

        using StereoGain = model::StereoGain;

        /** Stereo pan law gain calculation (ADR-0128). */
        StereoGain panGains (model::PanLaw law, float volume, float pan) noexcept
        {
            return model::panLawGains (law, volume, pan);
        }

        void storeMax (std::atomic<float>& target, float value) noexcept
        {
            auto current = target.load (std::memory_order_relaxed);
            while (value > current && ! target.compare_exchange_weak (current, value, std::memory_order_relaxed))
            {
            }
        }

        constexpr double idleWakeSeconds = 10.0;

        std::string encodeState (const std::vector<std::uint8_t>& bytes)
        {
            return juce::Base64::toBase64 (bytes.data(), bytes.size()).toStdString();
        }

        bool decodeState (const std::string& text, std::vector<std::uint8_t>& bytes)
        {
            juce::MemoryOutputStream out;
            if (text.empty() || text.size() > HostedPlugin::maxStateBytes / 3 * 4 + 4
                || ! juce::Base64::convertFromBase64 (out, juce::StringRef (text.c_str())))
                return false;
            const auto* p = static_cast<const std::uint8_t*> (out.getData());
            bytes.assign (p, p + out.getDataSize());
            return true;
        }

        /** Applies a song's stored state to a freshly loaded plugin. Returns an error or "". */
        std::string restoreState (HostedPlugin& plugin, const std::string& stored)
        {
            if (stored.empty())
                return {};
            std::vector<std::uint8_t> bytes;
            if (! decodeState (stored, bytes))
                return "its saved settings are damaged, so it starts with its defaults";
            if (! plugin.loadState (bytes))
                return "it did not accept its saved settings, so it starts with its defaults";
            return {};
        }

        std::uint8_t toMidiVelocity (float v) noexcept
        {
            return static_cast<std::uint8_t> (std::clamp (static_cast<int> (std::lround (v * 127.0f)), 1, 127));
        }

        std::unique_ptr<HostedPlugin> loadThirdPartyPlugin (const PluginLoadPolicy& policy,
                                                            const std::string& pluginPath,
                                                            double sr, int bs,
                                                            std::string& error,
                                                            PluginRole prefer,
                                                            bool& usedSandboxOut)
        {
            usedSandboxOut = false;
            const auto filePath = core::pathFromUtf8 (pluginPath);
            if (policy.sandboxThirdParty)
            {
                auto helper = policy.sandboxHelperExe;
                if (! helper.existsAsFile())
                    helper = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
                if (helper.existsAsFile())
                {
                    SandboxCrashCallback crashCb;
                    if (policy.onSandboxCrash)
                    {
                        auto cb = policy.onSandboxCrash;
                        crashCb = [cb = std::move (cb), pluginPath] (const std::string& reason)
                        {
                            cb (pluginPath, reason);
                        };
                    }
                    std::string sandboxError;
                    bool launchFailed = false;
                    auto sandboxed = loadPluginFileSandboxed (helper, filePath, sr, bs, sandboxError, prefer,
                                                              std::move (crashCb), {},
                                                              SandboxedHostedPlugin::defaultBlockWatchdogMs,
                                                              &launchFailed);
                    if (sandboxed != nullptr)
                    {
                        usedSandboxOut = true;
                        return sandboxed;
                    }
                    if (! launchFailed)
                    {
                        error = sandboxError.empty() ? "sandboxed plugin could not be loaded" : sandboxError;
                        return nullptr;
                    }
                }
            }
            return loadPluginFile (filePath, sr, bs, error, prefer);
        }
    }

    // ---------------------------------------------------------------------------------
    struct ProjectPlayer::InstrumentRuntime
    {
        model::Id id = model::invalidId;
        model::InstrumentKind kind = model::InstrumentKind::synth;
        std::string preset, pluginPath;
        int bank = 0, program = 0;
        std::string soundFont;
        std::string samplerKey;   // every sampler setting, so a change makes a new runtime
        int cutGroup = 0;
        model::synth::Patch synthPatch;   // the Studio Synth sound last sent to builtIn
        model::PluckedSettings pluckedSettings;   // the Plucked Strings settings last sent to builtIn (F14, ADR-0165)
        model::instruments::MrInstrumentState mrState;   // the Mr Instrument state last sent to builtIn (ADR-0207)

        model::drummer::Kit drummerKit;   // Mr Drummer's kit last sent to builtIn (ADR-0226)
        DrummerInstrument* drummer = nullptr;   // builtIn, when it is a Mr Drummer

        std::unique_ptr<BuiltInInstrument> builtIn;
        std::unique_ptr<HostedPlugin> plugin;
        bool pluginPrepared = false;
        bool pluginSandboxed = false;

        juce::MidiBuffer midi;
        juce::MidiBuffer channelScratch;   // audio thread: midi moved to the plugin's MIDI channel
        juce::AudioBuffer<float> buffer;
        /** Audio thread: notes started by the song and not yet ended, per MIDI channel, since note
            groups (ADR-0068) and articulation switches play on channels other than the first. A single
            set sent every note-off on channel 1, so notes on other channels hung (audit H7). */
        struct HeldNotes
        {
            std::array<std::bitset<128>, 16> byChannel {};
            [[nodiscard]] bool any() const noexcept
            {
                return std::any_of (byChannel.begin(), byChannel.end(), [] (const auto& b) { return b.any(); });
            }
            [[nodiscard]] bool none() const noexcept { return ! any(); }
            void reset() noexcept { for (auto& b : byChannel) b.reset(); }
            /** Adds a note-off for every held note, on its own channel, and forgets them. */
            void releaseAll (juce::MidiBuffer& midi, int samplePosition)
            {
                for (int ch = 0; ch < 16; ++ch)
                {
                    auto& keys = byChannel[static_cast<size_t> (ch)];
                    for (int key = 0; key < 128 && keys.any(); ++key)
                        if (keys.test (static_cast<size_t> (key)))
                        {
                            midi.addEvent (juce::MidiMessage::noteOff (ch + 1, key), samplePosition);
                            keys.reset (static_cast<size_t> (key));
                        }
                }
            }
        };
        HeldNotes held;
        std::array<std::int16_t, model::lastControlLane + 1> chase {};   // audio thread: controller scratch for chasing
        int awakeSamples = 0;   // audio thread: an idle instrument keeps running this long after MIDI

        ~InstrumentRuntime()
        {
            if (plugin != nullptr && pluginPrepared)
                plugin->release();
        }

        void prepare (double sr, int block)
        {
            midi.ensureSize (midiBytesPerRuntime);
            channelScratch.ensureSize (midiBytesPerRuntime);
            buffer.setSize (2, block);
            buffer.clear();
            held.reset();

            if (builtIn != nullptr)
                builtIn->prepare (sr);

            if (plugin != nullptr)
            {
                if (pluginPrepared)
                    plugin->release();
                std::string error;
                pluginPrepared = plugin->prepare (sr, block, error);
            }
        }

        void releaseResources()
        {
            if (plugin != nullptr && pluginPrepared)
                plugin->release();
            pluginPrepared = false;
        }

        [[nodiscard]] bool canRender() const noexcept
        {
            return builtIn != nullptr || (plugin != nullptr && pluginPrepared);
        }
    };

    struct ProjectPlayer::EffectRuntime
    {
        std::string type, pluginPath;
        std::unique_ptr<dsp::Effect> builtIn;
        std::string lastBuiltInState;
        std::string irPathA, irPathB;
        bool irAlign = true;
        double irPreparedRate = 0.0;
        dsp::mrAmp::RawIr cachedIrA, cachedIrB;
        bool irMissingA = false, irMissingB = false;
        std::unique_ptr<HostedPlugin> plugin;
        bool prepared = false;
        bool pluginSandboxed = false;
        bool bypassed = false;       // message thread (under runtimeMutex): latest bypass state
        float bypassMix = 1.0f;      // audio thread: 0 = dry (bypassed), 1 = wet (active) (ADR-0126)
        bool bypassPrimed = false;   // audio thread: false until first block sets initial bypassMix

        ~EffectRuntime() { releaseResources(); }

        void prepare (double sr, int block)
        {
            bypassMix = 1.0f;
            bypassPrimed = false;
            if (builtIn != nullptr)
            {
                builtIn->prepare (sr, block);
                if (builtIn->type() == dsp::EffectType::mrAmp
                    && std::abs (irPreparedRate - sr) > 1.0e-3
                    && (! cachedIrA.empty() || ! cachedIrB.empty()))
                {
                    dsp::mrAmp::setUserIrBank (*builtIn, dsp::mrAmp::prepareUserIrPair (cachedIrA, cachedIrB, sr, irAlign));
                    irPreparedRate = sr;
                }
                prepared = true;
                return;
            }
            releaseResources();
            std::string error;
            prepared = plugin != nullptr && plugin->prepare (sr, block, error);
        }

        void releaseResources()
        {
            if (plugin != nullptr && prepared)
                plugin->release();
            prepared = false;
        }

        [[nodiscard]] bool matches (const model::Effect& e) const noexcept
        {
            return e.type == type && (! e.isPlugin() || e.pluginPath == pluginPath);
        }
    };

    struct ProjectPlayer::Snapshot
    {
        struct Event
        {
            double beat = 0.0;
            InstrumentRuntime* instrument = nullptr;
            std::uint8_t status = 0, key = 0, velocity = 0;
            std::uint8_t channel = 0;   // note group (ADR-0068): plugins hear it as a MIDI channel offset
            std::uint8_t aux = 0;       // status 0xf0 (note expression): velocity = type, aux and value its data
            std::uint16_t value = 0;
        };

        /** Key switches in force from each articulation change, for chasing (ADR-0106). */
        struct KeySwitchChase
        {
            InstrumentRuntime* instrument = nullptr;
            std::vector<std::pair<double, std::vector<std::array<std::uint8_t, 3>>>> points;   // sorted by beat: status|channel, key, velocity
        };
        std::vector<KeySwitchChase> keySwitchChases;

        struct AudioClipPlay
        {
            double startBeat = 0.0, endBeat = 0.0, offsetSeconds = 0.0;
            double startSeconds = 0.0;   // song time of startBeat (the tempo map applied)
            float gain = 1.0f;
            double fadeInBeats = 0.0, fadeOutBeats = 0.0;
            model::FadeShape fadeInShape = model::FadeShape::linear, fadeOutShape = model::FadeShape::linear;
            double crossfadeInBeats = 0.0, crossfadeOutBeats = 0.0;   // automatic, over overlaps
            bool loop = false;
            const AudioAsset* asset = nullptr;
            int channel = 0;
            // Non-destructive Per-Item (Clip) FX chain (P2-2, ADR-0176)
            std::vector<EffectRuntime*> clipEffects;
            int fxLatencySamples = 0;
            double tailEndBeat = 0.0;    // endBeat + fxTailSeconds (converted to beats) when clipEffects non-empty
        };

        struct InstrumentSlot
        {
            model::Id id = model::invalidId;
            InstrumentRuntime* runtime = nullptr;
            int channel = 0;
            StereoGain gain;
            bool muted = false;
            bool idle = false;       // only frozen tracks use it: it runs only for previews and live play
            int midiChannel = 1;     // plugins get their MIDI on this channel (ADR-0036)
            std::bitset<model::lastControlLane + 1> controlLanes;   // controller lanes the song plays on it
            /** Mr Drummer's pads with a mixer channel of their own; -1 = the instrument's (ADR-0226). */
            std::array<std::int16_t, static_cast<size_t> (model::drummer::padCount)> padChannels = []
            {
                std::array<std::int16_t, static_cast<size_t> (model::drummer::padCount)> none {};
                none.fill (-1);
                return none;
            }();
        };

        struct EffectSlot
        {
            EffectRuntime* runtime = nullptr;
            int sidechain = -1;                  // channel whose tap keys this effect, -1 = itself
            size_t modelIndex = 0;               // index in MixerChannel::effects
            bool bypassed = false;               // kept in snapshot for click-free bypass crossfade (ADR-0126)
            int sidechainDelay = 0;              // delay compensation for the sidechain tap, samples (ADR-0126)
            dsp::StereoDelay* sidechainLine = nullptr;
        };

        struct SendPlay
        {
            int target = 0;
            float level = 0.0f;
            float baseLevel = 0.0f;                // static signed level, before automation (ADR-0181)
            float sign = 1.0f;                     // +1 or -1 (polarity inversion)
            bool preFader = false;
            bool drivenByAutomation = false;       // true when an active non-overridden lane drives this chunk
            int delay = 0;                         // delay compensation, samples
            dsp::StereoDelay* line = nullptr;      // set when delay > 0
        };

        struct AutomationPlay
        {
            model::AutomationLane lane;          // a copy: points read on the audio thread
            EffectRuntime* effect = nullptr;     // effectParam only
            int paramIndex = -1;                 // built-in parameter, or plugin parameter index
            int sendIndex = -1;                  // sendLevel only: index into channels[lane.channel].sends
            float lastSent = -1.0f;              // plugin lanes: only changes are sent
        };

        struct ChannelState
        {
            bool active = false;
            bool audible = true;
            bool needsTap = false;   // keeps a post-effects, pre-fader copy (keys, pre-fader sends)
            bool mono = false;       // sum to mono after the effects
            int directOut = 0;       // -1 nowhere, 0 output channel, k >= 1 device output pair k
            int output = 0;
            StereoGain gain;
            float volume = 0.8f, pan = 0.0f;   // fader values, before automation
            float vcaGain = 1.0f;              // non-destructive VCA multiplier (ADR-0128)
            std::vector<EffectSlot> effects;
            std::vector<SendPlay> sends;
            // FL-style controls after the effects (ADR-0069)
            bool eqOn = false;
            dsp::ChannelEqSettings eq;
            bool invert = false, swap = false;
            float separation = 0.0f;
            float delayMs = 0.0f;                     // track delay
            dsp::StereoDelay* trackDelay = nullptr;
            int outputDelay = 0;                      // delay compensation on the way to the output
            dsp::StereoDelay* outputLine = nullptr;
            int inputDelay = 0;                       // delay compensation on direct sources before inserts (ADR-0126)
            dsp::StereoDelay* inputLine = nullptr;
        };

        std::uint64_t eventsHash = 0;
        model::PanLaw panLaw = model::PanLaw::linear0dB;
        double bpm = 120.0;                         // the song's tempo before its first tempo point
        std::vector<model::TempoPoint> tempoPoints;  // the tempo map (ADR-0033)
        [[nodiscard]] double tempoAt (double beat) const noexcept { return model::tempo::at (bpm, tempoPoints, beat); }
        [[nodiscard]] double secondsAt (double beat) const noexcept { return model::tempo::secondsAt (bpm, tempoPoints, beat); }
        double beatsPerBar = 4.0;
        int timeSigNumerator = 4, timeSigDenominator = 4;
        bool loop = false;
        double loopStart = 0.0, loopEnd = 0.0;

        std::vector<Event> events;   // sorted by beat: note-offs, then controllers, then note-ons at equal beats
        std::vector<Event> controlEvents;   // the controller events alone, for chasing
        std::vector<AudioClipPlay> audioClips;
        std::vector<InstrumentSlot> instruments;
        std::array<ChannelState, ProjectPlayer::numChannels> channels {};
        std::uint32_t directOutPairMask = 0;   // bit k = hardware output pair k used by a channel direct-out
        std::vector<int> order;   // channels 1..N in mixing order (sources before buses)
        std::vector<AutomationPlay> automation;
        struct MonitorFeed
        {
            int channel = 1;   // mixer channel that plays the input
            int first = 0;     // first device input
            int count = 2;     // 1 = mono (to both sides), 2 = a stereo pair
            bool operator== (const MonitorFeed&) const = default;
        };
        std::vector<MonitorFeed> monitorChannels;   // tracks monitoring their input (ADR-0047)

        struct PadPlay
        {
            const AudioAsset* asset = nullptr;
            double lengthBeats = 0.0;
            float gain = 1.0f;
            int channel = 0;
            int group = 0;
            bool oneShot = false;
        };
        std::array<PadPlay, model::Looper::numPads> pads {};
        double launchQuantum = 4.0;   // beats between launch boundaries; 0 = at once
        bool launchOnLoop = false;    // launch points are the longest playing loop's starts
        bool hearInput = false;       // the input plays to the master (the looper's monitor)

        // Ownership: keeps everything above alive for as long as this snapshot lives.
        std::vector<std::shared_ptr<InstrumentRuntime>> keepInstruments;
        std::vector<std::shared_ptr<EffectRuntime>> keepEffects;
        std::vector<std::shared_ptr<const AudioAsset>> keepAudio;
        std::vector<std::shared_ptr<dsp::StereoDelay>> keepDelays;

        InstrumentSlot* findInstrument (model::Id id) noexcept
        {
            for (auto& slot : instruments)
                if (slot.id == id)
                    return &slot;
            return nullptr;
        }
    };

    // ---------------------------------------------------------------------------------
    struct ProjectPlayer::LoopRecording
    {
        int pad = 0;
        bool overdub = false;
        // lengthBeats, lengthSamples and startBeat are set by the audio thread (an open recording gets its
        // length when it closes) and read by the message thread for progress: atomics (audit H4).
        std::atomic<double> lengthBeats { 0.0 };
        int latency = 0;             // samples read before the loop's first sample
        std::atomic<int> lengthSamples { 0 };
        double rate = 44100.0;
        juce::AudioBuffer<float> buffer;   // latency + lengthSamples frames, stereo
        std::atomic<int> phase { static_cast<int> (LoopRecordPhase::armed) };
        std::atomic<int> written { 0 };
        std::atomic<double> startBeat { 0.0 };   // looper clock beat the recording started on (audio thread)
        double bpm = 120.0;          // the tempo it was armed at
        bool open = false;           // length decided when it is closed
        bool atOnce = false;         // starts on the next block (a free loop)
        double countInBeats = 0.0;
        double notBefore = -1.0;     // audio thread: earliest start beat, set when first seen
        int capacity = 0;            // open recordings: most loop frames the buffer holds
        double capacityBeats = 0.0;
        std::atomic<bool> closeRequested { false };

        [[nodiscard]] int total() const noexcept { return latency + (open && lengthSamples.load() == 0 ? capacity : lengthSamples.load()); }
        [[nodiscard]] LoopRecordPhase state() const noexcept { return static_cast<LoopRecordPhase> (phase.load()); }
        bool advance (LoopRecordPhase from, LoopRecordPhase to) noexcept
        {
            auto expected = static_cast<int> (from);
            return phase.compare_exchange_strong (expected, static_cast<int> (to));
        }
    };

    /** Touches the pages of streamed audio a few seconds ahead of the playhead (ADR-0120). */
    class ProjectPlayer::Prefetcher final : public juce::Thread
    {
    public:
        explicit Prefetcher (ProjectPlayer& p) : juce::Thread ("Music Studio audio read-ahead"), player (p) {}
        ~Prefetcher() override { stopThread (2000); }

        void run() override
        {
            while (! threadShouldExit())
            {
                player.prefetchOnce();
                wait (20);
            }
        }

    private:
        ProjectPlayer& player;
    };

    void ProjectPlayer::prefetchOnce()
    {
        constexpr double aheadSeconds = 3.0;
        PrefetchPlan plan;
        {
            const std::lock_guard lock (prefetchMutex);
            if (prefetchPlan.clips.empty())
                return;
            plan = prefetchPlan;   // a copy: the touching below runs without the lock
        }
        const auto now = model::tempo::secondsAt (plan.bpm, plan.tempo, playhead.load (std::memory_order_relaxed));
        for (const auto& clip : plan.clips)
        {
            const auto from = std::max (now, clip.startSeconds), to = std::min (now + aheadSeconds, clip.endSeconds);
            if (to <= from || clip.asset == nullptr)
                continue;
            const auto rate = clip.asset->sampleRate;
            const auto frames = static_cast<std::int64_t> (clip.asset->buffer.getNumSamples());
            auto first = static_cast<std::int64_t> ((clip.offsetSeconds + from - clip.startSeconds) * rate) - 64;   // the resampler looks back too
            const auto count = static_cast<std::int64_t> ((to - from) * rate) + 128;
            if (clip.loop && frames > 1)
            {
                first = ((first % frames) + frames) % frames;
                disk::touch (*clip.asset, first, count);
                if (first + count > frames)
                    disk::touch (*clip.asset, 0, first + count - frames);   // the next pass starts again
            }
            else
                disk::touch (*clip.asset, first, count);
        }
    }

    ProjectPlayer::ProjectPlayer()
    {
        liveSendGain = std::make_unique<std::array<std::atomic<float>, liveSendTableSize>>();
        for (auto& g : *liveSendGain)
            g.store (-1.0f, std::memory_order_relaxed);
        formats.registerBasicFormats();
        setProject (model::Project {});
    }

    ProjectPlayer::~ProjectPlayer()
    {
        prefetcher.reset();   // stop the read-ahead before anything it reads goes away
        current.store (nullptr);
        loopRecording.store (nullptr);
        preview.store (nullptr);
        const std::lock_guard lock (runtimeMutex);
        retiredPreviews.clear();
        ownedPreview.reset();
        retired.clear();
        owned.reset();
        retiredRecordings.clear();
        ownedRecording.reset();
    }

    void ProjectPlayer::prepare (double newSampleRate, int maximumBlockSize)
    {
        const std::lock_guard lock (runtimeMutex);
        sampleRate = newSampleRate;
        blockSize = std::max (1, maximumBlockSize);
        dsp::prepareResampling();

        for (auto& bus : buses)
        {
            bus.setSize (2, blockSize);
            bus.clear();
        }
        for (auto& tap : taps)
        {
            tap.setSize (2, blockSize);
            tap.clear();
        }
        sendScratch.setSize (2, blockSize);
        sidechainScratch.setSize (2, blockSize);
        bypassScratch.setSize (2, blockSize);
        clipFxScratch.setSize (2, blockSize);
        for (auto& eq : channelEqs)
            eq.prepare (sampleRate);
        for (auto& [key, line] : delayCache)
            line->clear();
        loudness.prepare (sampleRate);
        smoothedL.fill (0.0f);
        smoothedR.fill (0.0f);
        smoothedPreFader.fill (0.0f);
        gainPrimed.fill (false);
        smoothedSendLevel.assign (static_cast<size_t> (numChannels) * static_cast<size_t> (numChannels), 0.0f);
        sendGainPrimed.assign (static_cast<size_t> (numChannels) * static_cast<size_t> (numChannels), 0);
        loopXfade = {};

        prepareRuntimesLocked();
    }

    void ProjectPlayer::prepareRuntimesLocked()
    {
        if (sampleRate <= 0.0)
            return;

        for (auto& [id, runtime] : instrumentCache)
            runtime->prepare (sampleRate, blockSize);

        for (auto& [id, effect] : effectCache)
            effect->prepare (sampleRate, blockSize);
    }

    void ProjectPlayer::release()
    {
        const std::lock_guard lock (runtimeMutex);
        for (auto& [id, runtime] : instrumentCache)
            runtime->releaseResources();
        for (auto& [id, effect] : effectCache)
            effect->releaseResources();
        sampleRate = 0.0;
    }

    void ProjectPlayer::playWithCountIn (double beats) noexcept
    {
        if (! playing.load())
            loudness.requestReset();
        chasePending.store (true);
        looperRestart.store (true);
        countIn.store (std::clamp (beats, 0.0, 64.0));
        epochCounter.fetch_add (1, std::memory_order_relaxed);
        playing.store (true);
    }

    void ProjectPlayer::stop() noexcept
    {
        playing.store (false);
        epochCounter.fetch_add (1, std::memory_order_relaxed);
        for (auto& state : padStates)
            state.store (static_cast<int> (PadState::stopped));
        countIn.store (0.0);
        pendingStopRelease.store (true);
    }

    void ProjectPlayer::setPlayheadBeat (double beat) noexcept
    {
        beat = std::max (0.0, beat);
        pendingSeek.store (beat);
        chasePending.store (true);
        epochCounter.fetch_add (1, std::memory_order_relaxed);
        playhead.store (beat);  // so the UI moves at once, even while stopped
    }

    void ProjectPlayer::previewNote (model::Id instrument, int key, float velocity, bool isNoteOn) noexcept
    {
        const juce::SpinLock::ScopedLockType lock (previewLock);
        const auto scope = previewFifo.write (1);
        if (scope.blockSize1 + scope.blockSize2 != 1)
            return;

        auto& e = previewEvents[static_cast<size_t> (scope.blockSize1 == 1 ? scope.startIndex1 : scope.startIndex2)];
        e.instrument = instrument;
        e.data[0] = isNoteOn ? 0x90 : 0x80;
        e.data[1] = static_cast<std::uint8_t> (std::clamp (key, 0, 127));
        e.data[2] = isNoteOn ? toMidiVelocity (velocity) : 0;
    }

    int ProjectPlayer::channelLatencySamples (int channel) const noexcept
    {
        return channel >= 0 && channel < numChannels ? latencyReport[static_cast<size_t> (channel)] : 0;
    }

    int ProjectPlayer::readSpectrum (float* dest, int count) const noexcept
    {
        if (dest == nullptr || count <= 0)
            return 0;
        const auto end = spectrumWritten.load (std::memory_order_acquire);
        const auto n = static_cast<int> (std::min<std::uint64_t> ({ end, static_cast<std::uint64_t> (count),
                                                                     static_cast<std::uint64_t> (spectrumCapacity) }));
        for (int i = 0; i < n; ++i)
            dest[i] = spectrumRing[static_cast<size_t> ((end - static_cast<std::uint64_t> (n) + static_cast<std::uint64_t> (i)) % spectrumCapacity)].load (std::memory_order_relaxed);
        return n;
    }

    int ProjectPlayer::readPreSpectrum (float* dest, int count) const noexcept
    {
        if (dest == nullptr || count <= 0 || spectrumPreRing == nullptr)
            return 0;
        const auto end = spectrumPreWritten.load (std::memory_order_acquire);
        const auto n = static_cast<int> (std::min<std::uint64_t> ({ end, static_cast<std::uint64_t> (count),
                                                                     static_cast<std::uint64_t> (spectrumCapacity) }));
        const auto& ring = *spectrumPreRing;
        for (int i = 0; i < n; ++i)
            dest[i] = ring[static_cast<size_t> ((end - static_cast<std::uint64_t> (n) + static_cast<std::uint64_t> (i)) % spectrumCapacity)].load (std::memory_order_relaxed);
        return n;
    }

    LevelReading ProjectPlayer::takeChannelPeak (int channel) noexcept
    {
        if (channel < 0 || channel >= numChannels)
            return {};
        auto& p = peaks[static_cast<size_t> (channel)];
        return { p.left.exchange (0.0f, std::memory_order_relaxed), p.right.exchange (0.0f, std::memory_order_relaxed) };
    }

    LevelReading ProjectPlayer::readChannelPeak (int channel) const noexcept
    {
        if (channel < 0 || channel >= numChannels)
            return {};
        const auto& p = livePeaks[static_cast<size_t> (channel)];
        return { p.left.load (std::memory_order_relaxed), p.right.load (std::memory_order_relaxed) };
    }

    bool ProjectPlayer::hasActiveSend (int fromChannel, int toChannel) const noexcept
    {
        if (fromChannel <= 0 || fromChannel >= numChannels || toChannel <= 0 || toChannel >= numChannels || fromChannel == toChannel)
            return false;
        const std::lock_guard lock (runtimeMutex);
        if (owned == nullptr)
            return false;
        const auto& sends = owned->channels[static_cast<size_t> (fromChannel)].sends;
        return std::any_of (sends.begin(), sends.end(), [toChannel] (const Snapshot::SendPlay& s) { return s.target == toChannel; });
    }

    void ProjectPlayer::setLiveSendLevel (int fromChannel, int toChannel, float level) noexcept
    {
        if (liveSendGain == nullptr || fromChannel <= 0 || fromChannel >= numChannels
            || toChannel <= 0 || toChannel >= numChannels || fromChannel == toChannel)
            return;
        const float clamped = std::isfinite (level) ? std::clamp (level, 0.0f, model::Send::maxLevel) : 0.0f;
        const size_t key = static_cast<size_t> (fromChannel) * static_cast<size_t> (numChannels) + static_cast<size_t> (toChannel);
        if (key < liveSendGain->size())
        {
            (*liveSendGain)[key].store (clamped, std::memory_order_relaxed);
            liveSendDirty.store (true, std::memory_order_relaxed);
        }
    }

    int ProjectPlayer::capturePluginStates (model::Project& project)
    {
        const std::lock_guard lock (runtimeMutex);
        int changed = 0;
        auto capture = [&changed] (HostedPlugin* plugin, model::SharedBlob& stored)
        {
            std::vector<std::uint8_t> bytes;
            if (plugin == nullptr || ! plugin->saveState (bytes) || bytes.empty())
                return;  // keep whatever the song had: never replace settings with nothing
            if (auto text = encodeState (bytes); stored != text)
            {
                stored = std::move (text);
                ++changed;
            }
        };

        for (auto& inst : project.instruments)
            if (inst.kind == model::InstrumentKind::plugin)
                if (const auto it = instrumentCache.find (inst.id); it != instrumentCache.end())
                    capture (it->second->plugin.get(), inst.pluginState);

        for (auto& channel : project.mixer)
            for (auto& fx : channel.effects)
            {
                const auto it = effectCache.find (fx.id);
                if (it == effectCache.end() || ! it->second->matches (fx))
                    continue;
                if (fx.isPlugin())
                    capture (it->second->plugin.get(), fx.pluginState);
                else if (it->second->builtIn != nullptr)
                {
                    auto state = it->second->builtIn->saveState();
                    if (! state.empty() && state != fx.pluginState.str())
                    {
                        fx.pluginState = model::SharedBlob (std::move (state));
                        it->second->lastBuiltInState = fx.pluginState.str();
                        ++changed;
                    }
                }
            }
        return changed;
    }

    void ProjectPlayer::forgetRuntimes()
    {
        const std::lock_guard lock (runtimeMutex);
        // Published snapshots keep their own references, so the audio thread is unaffected.
        instrumentCache.clear();
        effectCache.clear();
    }

    std::vector<HostedPlugin*> ProjectPlayer::plugins() const
    {
        const std::lock_guard lock (runtimeMutex);
        std::vector<HostedPlugin*> out;
        for (const auto& [id, runtime] : instrumentCache)
            if (runtime->plugin != nullptr)
                out.push_back (runtime->plugin.get());
        for (const auto& [id, effect] : effectCache)
            if (effect->plugin != nullptr)
                out.push_back (effect->plugin.get());
        return out;
    }

    std::vector<std::string> ProjectPlayer::problems() const
    {
        const std::lock_guard lock (runtimeMutex);
        return loadProblems;
    }

    std::vector<std::string> ProjectPlayer::skippedPlugins() const
    {
        const std::lock_guard lock (runtimeMutex);
        return skippedPluginList;
    }

    void ProjectPlayer::setPluginLoadPolicy (PluginLoadPolicy policy)
    {
        const std::lock_guard lock (runtimeMutex);
        pluginLoadPolicy = std::move (policy);
    }

    HostedPlugin* ProjectPlayer::instrumentPlugin (model::Id instrument) const
    {
        const std::lock_guard lock (runtimeMutex);
        const auto it = instrumentCache.find (instrument);
        return it != instrumentCache.end() ? it->second->plugin.get() : nullptr;
    }

    HostedPlugin* ProjectPlayer::effectPlugin (model::Id effect) const
    {
        const std::lock_guard lock (runtimeMutex);
        const auto it = effectCache.find (effect);
        return it != effectCache.end() ? it->second->plugin.get() : nullptr;
    }

    bool ProjectPlayer::isInstrumentInEffectSlot (model::Id effect) const
    {
        const std::lock_guard lock (runtimeMutex);
        return instrumentInserts.count (effect) > 0;
    }

    const dsp::Effect* ProjectPlayer::builtInEffect (model::Id effect) const
    {
        const std::lock_guard lock (runtimeMutex);
        const auto it = effectCache.find (effect);
        return it != effectCache.end() && ! it->second->bypassed ? it->second->builtIn.get() : nullptr;
    }

    std::shared_ptr<const AudioAsset> ProjectPlayer::loadAudio (const std::string& utf8Path)
    {
        const std::lock_guard lock (runtimeMutex);

        if (const auto it = audioCache.find (utf8Path); it != audioCache.end())
            return it->second;

        const juce::File file (juce::String::fromUTF8 (utf8Path.c_str()));
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr || reader->sampleRate <= 0.0)
            return nullptr;

        const auto maxFrames = static_cast<juce::int64> (maxAudioFileSeconds * reader->sampleRate);
        const auto frames = static_cast<int> (std::min (reader->lengthInSamples, maxFrames));
        const auto channels = static_cast<int> (std::min (2u, reader->numChannels));

        auto asset = std::make_shared<AudioAsset>();
        asset->sampleRate = reader->sampleRate;
        {
            // A loop file says so in its ACID chunk (not marked one-shot). Sampler-chunk loop
            // points are left out: instrument samples carry them for sustain, not as music loops.
            const auto& meta = reader->metadataValues;
            asset->loopHint = meta.containsKey (juce::WavAudioFormat::acidOneShot)
                              && meta[juce::WavAudioFormat::acidOneShot].getIntValue() == 0;
        }
        // Long files play from disk (ADR-0120); if the cache cannot be written, they load into memory.
        if (static_cast<double> (frames) / reader->sampleRate > streamAfterSeconds)
        {
            std::string error;
            if (auto streamed = disk::decodeToDisk (*reader, frames, channels, streamFolder == juce::File() ? disk::cacheFolder() : streamFolder, error))
            {
                streamed->loopHint = asset->loopHint;
                audioCache[utf8Path] = streamed;
                return streamed;
            }
            juce::Logger::writeToLog ("Audio stays in memory: " + juce::String (error));
        }

        asset->buffer.setSize (channels, frames);
        reader->read (&asset->buffer, 0, frames, 0, true, channels > 1);

        const auto numPeaks = (frames + AudioAsset::framesPerPeak - 1) / AudioAsset::framesPerPeak;
        const bool stereo = channels > 1;
        asset->channelPeaks[0].resize (static_cast<size_t> (numPeaks));
        if (stereo)
            asset->channelPeaks[1].resize (static_cast<size_t> (numPeaks));
        const float* ch0 = asset->buffer.getReadPointer (0);
        const float* ch1 = stereo ? asset->buffer.getReadPointer (1) : nullptr;
        for (int p = 0; p < numPeaks; ++p)
        {
            float lo0 = 0.0f, hi0 = 0.0f, lo1 = 0.0f, hi1 = 0.0f;
            double sumSq0 = 0.0, sumSq1 = 0.0;
            const auto start = p * AudioAsset::framesPerPeak;
            const auto end = std::min (frames, start + AudioAsset::framesPerPeak);
            const auto count = std::max (1, end - start);
            for (int i = start; i < end; ++i)
            {
                const float s0 = ch0[i];
                lo0 = std::min (lo0, s0);
                hi0 = std::max (hi0, s0);
                sumSq0 += static_cast<double> (s0) * s0;
                if (stereo)
                {
                    const float s1 = ch1[i];
                    lo1 = std::min (lo1, s1);
                    hi1 = std::max (hi1, s1);
                    sumSq1 += static_cast<double> (s1) * s1;
                }
            }
            const auto idx = static_cast<size_t> (p);
            asset->channelPeaks[0][idx] = AudioAsset::PeakStats::pack (lo0, hi0, static_cast<float> (std::sqrt (sumSq0 / count)));
            if (stereo)
                asset->channelPeaks[1][idx] = AudioAsset::PeakStats::pack (lo1, hi1, static_cast<float> (std::sqrt (sumSq1 / count)));
        }

        audioCache[utf8Path] = asset;
        return asset;
    }

    void ProjectPlayer::setProject (const model::Project& project)
    {
        auto snap = std::make_unique<Snapshot>();

        // Snapshot transient PitchTune audition & Vocal Rider preview state before loading audio files.
        PitchTuneAudition activeAudition;
        VocalRiderPreview activeRiderPreview;
        {
            const std::lock_guard lock (runtimeMutex);
            activeAudition = pitchAudition;
            activeRiderPreview = riderPreview;
        }

        // Load audio first (takes the lock itself).
        std::map<std::string, std::shared_ptr<const AudioAsset>> assets;
        for (const auto& track : project.tracks)
            for (const auto& clip : track.clips)
                if (clip.kind == model::ClipKind::audio)
                {
                    const auto& path = (activeAudition.clipId == clip.id && ! activeAudition.fileOverride.empty())
                                           ? activeAudition.fileOverride
                                           : clip.audioFile;
                    if (! path.empty() && assets.count (path) == 0)
                        assets[path] = loadAudio (path);
                }
        for (const auto& track : project.tracks)
            if (track.frozen)
                for (const auto& stem : track.frozenStems)
                    if (! stem.file.empty() && assets.count (stem.file) == 0)
                        assets[stem.file] = loadAudio (stem.file);

        for (const auto& pad : project.looper.pads)
            if (! pad.audioFile.empty() && assets.count (pad.audioFile) == 0)
                assets[pad.audioFile] = loadAudio (pad.audioFile);

        for (const auto& inst : project.instruments)   // sampler instruments (ADR-0065 / F09 ADR-0161)
            if (inst.kind == model::InstrumentKind::sampler)
            {
                if (! inst.sampler.file.empty() && assets.count (inst.sampler.file) == 0)
                    assets[inst.sampler.file] = loadAudio (inst.sampler.file);
                for (const auto& z : inst.sampler.zones)
                    if (! z.file.empty() && assets.count (z.file) == 0)
                        assets[z.file] = loadAudio (z.file);
            }

        // Mr Drummer's layers (ADR-0226): the user's files and the built-in drums share one table.
        std::vector<std::string> drummerProblems;
        const FactoryDrumSession drumSession;
        for (const auto& inst : project.instruments)
            if (inst.drummer)
                for (const auto& pad : inst.drummer->pads)
                    for (const auto& layer : pad.layers)
                    {
                        const auto& key = layer.file.empty() ? layer.sound : layer.file;
                        if (key.empty())
                            continue;
                        auto it = assets.find (key);
                        if (it == assets.end())
                        {
                            std::string error;
                            it = assets.emplace (key, drummerSound (layer, error)).first;
                        }
                        if (it->second == nullptr)
                        {
                            std::string error;
                            (void) drummerSound (layer, error);
                            const auto problem = inst.name + ": " + error;
                            if (std::find (drummerProblems.begin(), drummerProblems.end(), problem) == drummerProblems.end())
                                drummerProblems.push_back (problem);
                        }
                    }

        const std::lock_guard lock (runtimeMutex);
        loadProblems = std::move (drummerProblems);
        skippedPluginList.clear();

        snap->panLaw = project.panLaw;
        snap->bpm = std::clamp (project.bpm, 20.0, 999.0);
        snap->tempoPoints = project.tempoPoints;
        snap->beatsPerBar = project.beatsPerBar();
        snap->timeSigNumerator = std::clamp (project.timeSigNumerator, 1, 64);
        snap->timeSigDenominator = std::clamp (project.timeSigDenominator, 1, 64);
        snap->loop = project.loopEnabled && project.loopEndBeat > project.loopStartBeat + 1.0e-6;
        snap->loopStart = std::max (0.0, project.loopStartBeat);
        snap->loopEnd = project.loopEndBeat;

        const auto numMixer = std::min (static_cast<int> (project.mixer.size()), numChannels);
        auto validChannel = [numMixer] (int c) { return c >= 0 && c < numMixer ? c : 0; };

        // Looper pads
        snap->launchQuantum = project.looper.quantize == model::LaunchQuantize::beat ? 1.0
                            : project.looper.quantize == model::LaunchQuantize::off ? 0.0 : snap->beatsPerBar;
        snap->launchOnLoop = project.looper.quantize == model::LaunchQuantize::loop;
        snap->hearInput = project.looper.hearInput;
        for (size_t i = 0; i < snap->pads.size(); ++i)
        {
            const auto& pad = project.looper.pads[i];
            if (pad.empty())
                continue;
            const auto it = assets.find (pad.audioFile);
            if (it == assets.end() || it->second == nullptr || it->second->buffer.getNumSamples() < 2)
            {
                loadProblems.push_back ("Looper pad " + std::to_string (i + 1) + ": cannot read " + pad.audioFile);
                continue;
            }
            auto& play = snap->pads[i];
            play.asset = it->second.get();
            play.lengthBeats = pad.lengthBeats;
            play.gain = std::clamp (pad.gain, 0.0f, 2.0f);
            play.channel = validChannel (pad.mixerChannel);
            play.group = std::clamp (pad.group, 0, model::LooperPad::numGroups);
            play.oneShot = pad.oneShot;
            snap->keepAudio.push_back (it->second);
        }

        // Input monitoring: the input plays through each monitoring track's channel, once.
        for (const auto& track : project.tracks)
        {
            const bool on = track.monitor == model::InputMonitor::always
                         || (track.monitor == model::InputMonitor::armed && track.armed);
            const Snapshot::MonitorFeed feed { validChannel (track.mixerChannel), track.input.first, track.input.channels };
            if (on && ! track.muted && ! track.input.none()
                && std::find (snap->monitorChannels.begin(), snap->monitorChannels.end(), feed) == snap->monitorChannels.end())
                snap->monitorChannels.push_back (feed);
        }

        // Mixer: routing graph (order, accepted connections, solo-in-place), then each channel.
        auto routed = project;
        routed.mixer.resize (static_cast<size_t> (numMixer));
        const auto graph = routed.mixGraph();
        for (const auto c : graph.order)
            snap->order.push_back (c);

        // Compute effective automation lanes up front so sends at static level 0 still enter the
        // mix snapshot when driven by a sendLevel automation lane or clip (ADR-0181).
        const auto effectiveAutoLanes = model::autoclips::effectiveLanes (project, [&project] (const model::AutomationLane& l) { return builtInRange (project, l); });
        std::set<std::pair<int, int>> automatedSends;
        for (const auto& lane : effectiveAutoLanes)
            if (lane.enabled && ! lane.points.empty() && lane.target == model::AutomationTarget::sendLevel
                && lane.channel > 0 && lane.channel < numMixer && lane.sendTarget > 0 && lane.sendTarget < numMixer)
                automatedSends.insert ({ lane.channel, lane.sendTarget });

        std::map<model::Id, std::shared_ptr<EffectRuntime>> newEffects;
        std::map<model::Id, std::string> newInstrumentInserts;
        for (int c = 0; c < numMixer; ++c)
        {
            const auto& mc = project.mixer[static_cast<size_t> (c)];
            auto& state = snap->channels[static_cast<size_t> (c)];
            state.active = true;
            state.audible = graph.audible[static_cast<size_t> (c)] && ! project.vcaMutesChannel (c);
            state.volume = std::clamp (mc.volume, 0.0f, 2.0f);
            state.pan = std::clamp (mc.pan, -1.0f, 1.0f);
            state.vcaGain = project.vcaGainForChannel (c);
            state.gain = panGains (c == 0 ? model::PanLaw::linear0dB : snap->panLaw, state.volume * state.vcaGain, state.pan);
            state.mono = mc.mono;
            state.directOut = c > 0 ? std::clamp (mc.directOut, -1, 32) : 0;
            if (state.directOut >= 1 && state.directOut <= 32)
                snap->directOutPairMask |= (1u << static_cast<unsigned> (state.directOut - 1));
            state.output = c > 0 && graph.hasEdge (c, mc.output) ? mc.output : 0;
            {
                auto eq = mc.eq;
                eq.clamp();
                state.eq = { eq.lowFreq, eq.lowGain, eq.midFreq, eq.midGain, eq.midWidth, eq.highFreq, eq.highGain };
                state.eqOn = eq.active();
            }
            state.invert = mc.invertPolarity;
            state.swap = mc.swapSides;
            state.separation = std::isfinite (mc.separation) ? std::clamp (mc.separation, -1.0f, 1.0f) : 0.0f;
            state.delayMs = std::isfinite (mc.delayMs) ? std::clamp (mc.delayMs, 0.0f, model::MixerChannel::maxDelayMs) : 0.0f;

            for (const auto& sd : mc.sends)
                if (c > 0 && graph.hasEdge (c, sd.target) && ! sd.muted
                    && (sd.level > 0.0f || automatedSends.count ({ c, sd.target }) > 0))
                {
                    const auto sign = sd.inverted ? -1.0f : 1.0f;
                    const auto base = std::clamp (sd.level, 0.0f, model::Send::maxLevel) * sign;
                    Snapshot::SendPlay sp;
                    sp.target = sd.target;
                    sp.level = base;
                    sp.baseLevel = base;
                    sp.sign = sign;
                    sp.preFader = sd.preFader;
                    state.sends.push_back (sp);
                    if (sd.preFader)
                        state.needsTap = true;
                }

            for (size_t fxIndex = 0; fxIndex < mc.effects.size(); ++fxIndex)
            {
                const auto& fx = mc.effects[fxIndex];
                if (fx.type.empty())
                    continue;

                bool isBypassed = fx.bypassed || ! mc.effectsOn;
                if (activeAudition.bypassEffectId != model::invalidId && fx.id == activeAudition.bypassEffectId)
                    isBypassed = true;
                else if (activeAudition.enableEffectId != model::invalidId && fx.id == activeAudition.enableEffectId)
                    isBypassed = ! mc.effectsOn;
                const auto cached = effectCache.find (fx.id);
                const bool haveCached = cached != effectCache.end() && cached->second->matches (fx)
                                        && (! fx.isPlugin() || cached->second->pluginSandboxed == pluginLoadPolicy.sandboxThirdParty)
                                        && newEffects.count (fx.id) == 0;
                if (fx.isPlugin() && pluginLoadPolicy.isBlocked (fx.pluginPath))
                {
                    const auto label = core::pathToUtf8 (core::pathFromUtf8 (fx.pluginPath).stem());
                    const auto why = pluginLoadPolicy.blockReason (fx.pluginPath);
                    const auto msg = mc.name + ": " + label + " (" + (why.empty() ? std::string ("blocked") : why)
                                     + ") — bypassed, settings preserved";
                    skippedPluginList.push_back (msg);
                    if (! isBypassed)
                        loadProblems.push_back (msg);
                    continue;
                }
                // Do not load an uncached third-party plugin while it starts bypassed.
                if (isBypassed && fx.isPlugin() && ! haveCached)
                    continue;

                if (fx.isPlugin())
                    if (const auto known = instrumentInserts.find (fx.id); known != instrumentInserts.end() && known->second == fx.pluginPath)
                    {
                        if (! isBypassed)
                            loadProblems.push_back (mc.name + ": " + instrumentInsertProblem (fx.pluginPath));
                        newInstrumentInserts[fx.id] = fx.pluginPath;
                        continue;
                    }

                std::shared_ptr<EffectRuntime> runtime;
                if (haveCached)
                {
                    runtime = cached->second;
                }
                else
                {
                    runtime = std::make_shared<EffectRuntime>();
                    runtime->type = fx.type;
                    runtime->pluginPath = fx.pluginPath;
                    if (fx.isPlugin())
                    {
                        const auto label = core::pathToUtf8 (core::pathFromUtf8 (fx.pluginPath).stem());
                        auto guardStage = [this, &fx, &label] (const char* stage, auto&& fn)
                        {
                            if (pluginLoadPolicy.onBeforeStage)
                                pluginLoadPolicy.onBeforeStage ({ fx.pluginPath, label, stage, pluginLoadPolicy.songName });
                            const juce::ScopeGuard clearStage { [this] { if (pluginLoadPolicy.onAfterStage) pluginLoadPolicy.onAfterStage(); } };
                            return fn();
                        };
                        std::string error;
                        bool usedSandbox = false;
                        runtime->plugin = guardStage ("load", [&]
                        {
                            return loadThirdPartyPlugin (pluginLoadPolicy, fx.pluginPath,
                                                         sampleRate > 0.0 ? sampleRate : 48000.0,
                                                         blockSize > 0 ? blockSize : 512, error,
                                                         PluginRole::effect, usedSandbox);
                        });
                        runtime->pluginSandboxed = usedSandbox;
                        if (runtime->plugin == nullptr)
                        {
                            loadProblems.push_back (mc.name + ": " + error);
                            continue;
                        }
                        if (runtime->plugin->info().isInstrument)
                        {
                            // Mixer slots take effects only; the song keeps the slot so nothing is lost.
                            loadProblems.push_back (mc.name + ": " + instrumentInsertProblem (fx.pluginPath));
                            newInstrumentInserts[fx.id] = fx.pluginPath;
                            continue;
                        }
                        const auto problem = guardStage ("restoreState", [&] { return restoreState (*runtime->plugin, fx.pluginState); });
                        if (! problem.empty())
                            loadProblems.push_back (mc.name + ": plugin effect loaded, but " + problem);
                        if (sampleRate > 0.0)
                            guardStage ("prepare", [&] { runtime->prepare (sampleRate, blockSize); return 0; });
                    }
                    else if (fx.isRetiredNative())
                    {
                        const auto* label = model::retiredNativeEffectDisplayName (fx.type);
                        loadProblems.push_back (mc.name + ": "
                                                + std::string (label != nullptr ? label : fx.type)
                                                + " is inactive (dry pass-through); audio may differ. Saved settings are preserved.");
                        continue;
                    }
                    else if (const auto type = dsp::effectTypeFromString (fx.type))
                    {
                        runtime->builtIn = dsp::createEffect (*type);
                        if (sampleRate > 0.0)
                            runtime->prepare (sampleRate, blockSize);
                    }
                    else
                    {
                        if (! isBypassed)
                            loadProblems.push_back (mc.name + ": unknown effect \"" + fx.type + "\"");
                        continue;
                    }
                }
                runtime->bypassed = isBypassed;

                // Parameters: defaults, then the song's values (thread-safe stores).
                if (runtime->builtIn != nullptr)
                {
                    if (fx.pluginState.str() != runtime->lastBuiltInState)
                    {
                        runtime->builtIn->loadState (fx.pluginState.str());
                        runtime->lastBuiltInState = fx.pluginState.str();
                    }
                    const auto& specs = dsp::paramSpecs (runtime->builtIn->type());
                    for (size_t i = 0; i < specs.size(); ++i)
                    {
                        const auto found = fx.params.find (specs[i].id);
                        runtime->builtIn->setParam (static_cast<int> (i), found != fx.params.end() ? found->second : specs[i].defaultValue);
                    }
                    // Automatic Song Info -> Key sync (VP11-VP15): derive exact 12-bit mask from model::scale
                    // and publish atomically for monitoring, playback, freeze and offline export (even with UI closed).
                    if (runtime->builtIn->type() == dsp::EffectType::mrAutoPitch)
                    {
                        const auto sk = model::scale::songKeyOf (project);
                        const auto mask = model::scale::pitchClassMask (sk);
                        dsp::mrAutoPitch::applyLinkedSongKey (*runtime->builtIn,
                                                              sk.has_value(),
                                                              sk ? sk->tonic : 0,
                                                              sk ? static_cast<int> (sk->mode) : 0,
                                                              mask);
                    }
                    // Transient Vocal Rider offline preview (ADR-0152): force Written Curve mode so RT ride
                    // never double-applies on top of the preview envelope.
                    if (activeRiderPreview.active()
                        && fx.id == activeRiderPreview.effectId
                        && runtime->builtIn->type() == dsp::EffectType::mrVocalRider)
                    {
                        runtime->builtIn->setParam (dsp::vocalRider::modeIndex, 0.0f);
                    }
                    // Mr Amp User Cabinet IR A/B (F07, ADR-0159): load, resample & align strictly off the audio thread.
                    if (runtime->builtIn->type() == dsp::EffectType::mrAmp)
                    {
                        const auto alignIt = fx.params.find ("irAlign");
                        const bool alignNow = alignIt != fx.params.end() ? (alignIt->second >= 0.5f) : true;
                        const auto cabModeIt = fx.params.find ("cabMode");
                        const bool userIrMode = cabModeIt != fx.params.end() && cabModeIt->second >= 0.5f;
                        const double targetSr = sampleRate > 0.0 ? sampleRate : 48000.0;
                        const bool recoveredA = runtime->irMissingA && ! fx.irPathA.empty()
                                             && juce::File (juce::String::fromUTF8 (fx.irPathA.c_str())).existsAsFile();
                        const bool recoveredB = runtime->irMissingB && ! fx.irPathB.empty()
                                             && juce::File (juce::String::fromUTF8 (fx.irPathB.c_str())).existsAsFile();

                        if (fx.irPathA != runtime->irPathA || fx.irPathB != runtime->irPathB
                            || alignNow != runtime->irAlign
                            || std::abs (targetSr - runtime->irPreparedRate) > 1.0e-3
                            || recoveredA || recoveredB)
                        {
                            if (fx.irPathA != runtime->irPathA || recoveredA)
                            {
                                runtime->irPathA = fx.irPathA;
                                runtime->cachedIrA = loadRawIrFile (formats, fx.irPathA, runtime->irMissingA);
                            }
                            if (fx.irPathB != runtime->irPathB || recoveredB)
                            {
                                runtime->irPathB = fx.irPathB;
                                runtime->cachedIrB = loadRawIrFile (formats, fx.irPathB, runtime->irMissingB);
                            }
                            runtime->irAlign = alignNow;
                            runtime->irPreparedRate = targetSr;
                            dsp::mrAmp::setUserIrBank (*runtime->builtIn,
                                                       dsp::mrAmp::prepareUserIrPair (runtime->cachedIrA, runtime->cachedIrB,
                                                                                      targetSr, alignNow));
                        }
                        if (userIrMode && runtime->irMissingA)
                            loadProblems.push_back (mc.name + ": Mr Amp User IR A is missing (" + fx.irPathA + ")");
                        if (userIrMode && runtime->irMissingB)
                            loadProblems.push_back (mc.name + ": Mr Amp User IR B is missing (" + fx.irPathB + ")");
                    }
                }

                Snapshot::EffectSlot slot { runtime.get(), -1, fxIndex, isBypassed, 0, nullptr };
                if (fx.sidechain > 0 && fx.sidechain < numMixer && (c == 0 || graph.hasEdge (fx.sidechain, c)))
                {
                    slot.sidechain = fx.sidechain;
                    snap->channels[static_cast<size_t> (fx.sidechain)].needsTap = true;
                }
                state.effects.push_back (slot);
                if (newEffects.count (fx.id) == 0)
                    newEffects[fx.id] = runtime;
                snap->keepEffects.push_back (runtime);
            }
        }

        // Non-destructive Per-Item (Clip) FX runtimes (P2-2, ADR-0176): reuse the same effectCache lifecycle.
        for (const auto& track : project.tracks)
        {
            for (const auto& clip : track.clips)
            {
                if (clip.kind != model::ClipKind::audio || clip.effects.empty())
                    continue;
                for (const auto& fx : clip.effects)
                {
                    if (fx.id == model::invalidId || fx.isPlugin())
                        continue;   // built-in Mr effects on clips; plugins stay on mixer inserts
                    const auto cached = effectCache.find (fx.id);
                    const bool haveCached = cached != effectCache.end()
                                            && cached->second->type == fx.type
                                            && newEffects.count (fx.id) == 0;
                    std::shared_ptr<EffectRuntime> runtime;
                    if (haveCached)
                    {
                        runtime = cached->second;
                    }
                    else if (fx.isRetiredNative())
                    {
                        const auto* label = model::retiredNativeEffectDisplayName (fx.type);
                        const std::string trName = track.name.empty() ? "Audio track" : track.name;
                        loadProblems.push_back (trName + " clip FX: "
                                                + std::string (label != nullptr ? label : fx.type)
                                                + " is inactive (dry pass-through); audio may differ. Saved settings are preserved.");
                        continue;
                    }
                    else if (const auto type = dsp::effectTypeFromString (fx.type))
                    {
                        runtime = std::make_shared<EffectRuntime>();
                        runtime->type = fx.type;
                        runtime->builtIn = dsp::createEffect (*type);
                        if (sampleRate > 0.0)
                            runtime->prepare (sampleRate, blockSize);
                    }
                    else
                    {
                        continue;
                    }
                    runtime->bypassed = fx.bypassed;
                    if (runtime->builtIn != nullptr)
                    {
                        if (fx.pluginState.str() != runtime->lastBuiltInState)
                        {
                            runtime->builtIn->loadState (fx.pluginState.str());
                            runtime->lastBuiltInState = fx.pluginState.str();
                        }
                        const auto& specs = dsp::paramSpecs (runtime->builtIn->type());
                        for (size_t i = 0; i < specs.size(); ++i)
                        {
                            const auto found = fx.params.find (specs[i].id);
                            runtime->builtIn->setParam (static_cast<int> (i), found != fx.params.end() ? found->second : specs[i].defaultValue);
                        }
                        if (runtime->builtIn->type() == dsp::EffectType::mrAutoPitch)
                        {
                            const auto sk = model::scale::songKeyOf (project);
                            const auto mask = model::scale::pitchClassMask (sk);
                            dsp::mrAutoPitch::applyLinkedSongKey (*runtime->builtIn,
                                                                  sk.has_value(),
                                                                  sk ? sk->tonic : 0,
                                                                  sk ? static_cast<int> (sk->mode) : 0,
                                                                  mask);
                        }
                    }
                    if (newEffects.count (fx.id) == 0)
                        newEffects[fx.id] = runtime;
                    snap->keepEffects.push_back (runtime);
                }
            }
        }
        effectCache = std::move (newEffects);
        instrumentInserts = std::move (newInstrumentInserts);

        // Automation lanes that point at something playable: volume, pan, send levels, built-in effect
        // parameters and plugin parameters ("plugin:<id>", values normalized 0..1).
        // Lanes come with the shown arrangement's automation clips written in (ADR-0085).
        for (const auto& lane : effectiveAutoLanes)
        {
            if (! lane.enabled || lane.points.empty() || lane.channel < 0 || lane.channel >= numMixer)
                continue;
            // While transiently previewing a Vocal Rider offline curve, supersede its existing rideGain lane
            if (activeRiderPreview.active()
                && lane.target == model::AutomationTarget::effectParam
                && lane.effectId == activeRiderPreview.effectId
                && lane.param == "rideGain")
                continue;
            Snapshot::AutomationPlay play;
            play.lane = lane;
            if (lane.target == model::AutomationTarget::effectParam)
            {
                const auto it = effectCache.find (lane.effectId);
                if (it == effectCache.end())
                    continue;
                play.effect = it->second.get();
                if (play.effect->builtIn != nullptr)
                    play.paramIndex = dsp::paramIndex (play.effect->builtIn->type(), lane.param);
                else if (play.effect->plugin != nullptr)
                    play.paramIndex = pluginParameterIndex (*play.effect->plugin, lane.param);
                if (play.paramIndex < 0)
                    continue;
            }
            else if (lane.target == model::AutomationTarget::sendLevel)
            {
                if (lane.channel <= 0 || lane.sendTarget <= 0 || lane.sendTarget >= numMixer)
                    continue;
                const auto& sends = snap->channels[static_cast<size_t> (lane.channel)].sends;
                int found = -1;
                for (size_t i = 0; i < sends.size(); ++i)
                    if (sends[i].target == lane.sendTarget)
                    {
                        found = static_cast<int> (i);
                        break;
                    }
                if (found < 0)
                    continue;
                play.sendIndex = found;
            }
            snap->automation.push_back (std::move (play));
        }
        // Inject transient Vocal Rider preview lane (identical code path to committed automation)
        if (activeRiderPreview.active() && activeRiderPreview.channel < numMixer)
        {
            if (const auto it = effectCache.find (activeRiderPreview.effectId);
                it != effectCache.end() && it->second->builtIn != nullptr
                && it->second->builtIn->type() == dsp::EffectType::mrVocalRider)
            {
                model::AutomationLane previewLane;
                previewLane.id = static_cast<model::Id> (0x7ffffffffffffff0ULL); // non-zero sentinel so automationOverrides (0-initialized) never matches it
                previewLane.target = model::AutomationTarget::effectParam;
                previewLane.channel = activeRiderPreview.channel;
                previewLane.effectId = activeRiderPreview.effectId;
                previewLane.param = "rideGain";
                previewLane.enabled = true;
                previewLane.mode = model::AutomationMode::read;
                previewLane.points = activeRiderPreview.points;
                Snapshot::AutomationPlay riderPlay;
                riderPlay.lane = std::move (previewLane);
                riderPlay.effect = it->second.get();
                riderPlay.paramIndex = dsp::vocalRider::rideGainIndex;
                snap->automation.push_back (std::move (riderPlay));
            }
        }

        // Instruments
        std::map<model::Id, std::shared_ptr<InstrumentRuntime>> newInstruments;
        const bool anyInstrumentSolo = std::any_of (project.instruments.begin(), project.instruments.end(),
                                                    [] (const model::Instrument& i) { return i.solo; });
        auto samplerKeyOf = [] (const model::Instrument& inst)
        {
            if (inst.kind != model::InstrumentKind::sampler)
                return std::string();
            const auto& sm = inst.sampler;
            auto key = sm.file + "|" + std::to_string (sm.rootKey) + "|" + std::to_string (sm.pitch) + "|" + std::to_string (sm.attack)
                     + "|" + std::to_string (sm.decay) + "|" + std::to_string (sm.sustain) + "|" + std::to_string (sm.release)
                     + "|" + (sm.oneShot ? "1" : "0") + (sm.reverse ? "1" : "0") + "|" + std::to_string (sm.cutGroup);
            for (const auto& z : sm.zones)
                key += ";" + z.file + ":" + std::to_string (z.rootKey) + ":" + std::to_string (z.lowKey) + "-" + std::to_string (z.highKey)
                     + ":" + std::to_string (z.lowVelocity) + "-" + std::to_string (z.highVelocity)
                     + ":rr" + std::to_string (z.roundRobinGroup) + (z.releaseTrigger ? ":rel" : "")
                     + ":" + std::to_string (z.gainDb) + ":" + std::to_string (z.tuneCents);
            return key;
        };
        auto drummerSoundsOf = [&assets] (const model::drummer::Kit& kit)
        {
            DrummerSounds sounds;
            for (const auto& pad : kit.pads)
            {
                auto& row = sounds.emplace_back();
                for (const auto& layer : pad.layers)
                {
                    const auto it = assets.find (layer.file.empty() ? layer.sound : layer.file);
                    row.push_back (it != assets.end() ? it->second : nullptr);
                }
            }
            return sounds;
        };
        for (const auto& inst : project.instruments)
        {
            std::shared_ptr<InstrumentRuntime> runtime;
            const auto it = instrumentCache.find (inst.id);

            const bool sameSound = inst.kind != model::InstrumentKind::soundfont
                                   || (it != instrumentCache.end() && it->second->bank == inst.bank
                                       && it->second->program == inst.program && it->second->soundFont == inst.soundFont);
            const bool pluginBlocked = inst.kind == model::InstrumentKind::plugin && pluginLoadPolicy.isBlocked (inst.pluginPath);
            if (! pluginBlocked && it != instrumentCache.end() && it->second->kind == inst.kind && sameSound
                && it->second->preset == inst.preset && it->second->pluginPath == inst.pluginPath
                && it->second->samplerKey == samplerKeyOf (inst)
                && (inst.kind != model::InstrumentKind::plugin
                    || (it->second->plugin != nullptr && it->second->pluginSandboxed == pluginLoadPolicy.sandboxThirdParty)))
            {
                runtime = it->second;
                // An edited Studio Synth sound goes to the running synth, so playing notes carry on.
                if (inst.kind == model::InstrumentKind::synth && runtime->builtIn != nullptr)
                    if (const auto patch = model::synthPatchOf (inst); ! (patch == runtime->synthPatch))
                    {
                        runtime->synthPatch = patch;
                        runtime->builtIn->setSynthPatch (patch);
                    }
                // Live Plucked Strings settings update smoothly without dropping ringing strings (F14, ADR-0165).
                if (inst.kind == model::InstrumentKind::plucked && runtime->builtIn != nullptr
                    && ! (inst.plucked == runtime->pluckedSettings))
                {
                    runtime->pluckedSettings = inst.plucked;
                    runtime->builtIn->setPluckedSettings (inst.plucked);
                }
                // Live Mr Instrument state updates smoothly without rebuilding runtime (ADR-0207).
                if (inst.kind == model::InstrumentKind::mrInstrument && runtime->builtIn != nullptr)
                {
                    const auto desired = inst.mrInstrument ? *inst.mrInstrument
                                                           : model::instruments::defaultStateForFamily (inst.preset);
                    if (! (desired == runtime->mrState))
                    {
                        runtime->mrState = desired;
                        runtime->builtIn->setMrInstrumentState (desired);
                    }
                }
                // An edited Mr Drummer kit is swapped in under the ringing drums (ADR-0226).
                if (runtime->drummer != nullptr && inst.drummer && ! (*inst.drummer == runtime->drummerKit))
                {
                    runtime->drummerKit = *inst.drummer;
                    runtime->drummer->setKit (*inst.drummer, drummerSoundsOf (*inst.drummer));
                }
            }
            else
            {
                runtime = std::make_shared<InstrumentRuntime>();
                runtime->id = inst.id;
                runtime->kind = inst.kind;
                runtime->preset = inst.preset;
                runtime->pluginPath = inst.pluginPath;
                runtime->bank = inst.bank;
                runtime->program = inst.program;
                runtime->soundFont = inst.soundFont;
                runtime->samplerKey = samplerKeyOf (inst);
                runtime->cutGroup = inst.kind == model::InstrumentKind::sampler ? inst.sampler.cutGroup : 0;

                if (inst.kind == model::InstrumentKind::sampler)
                {
                    const auto found = assets.find (inst.sampler.file);
                    auto sample = found != assets.end() ? found->second : nullptr;
                    if (sample == nullptr && ! inst.sampler.file.empty())
                        loadProblems.push_back (inst.name + ": cannot read the sample " + inst.sampler.file);
                    if (sample != nullptr)
                        snap->keepAudio.push_back (sample);
                    std::vector<SamplerZoneAsset> multiZones;
                    multiZones.reserve (inst.sampler.zones.size());
                    for (const auto& z : inst.sampler.zones)
                    {
                        const auto zIt = assets.find (z.file);
                        auto zAsset = zIt != assets.end() ? zIt->second : nullptr;
                        if (zAsset == nullptr && ! z.file.empty())
                            loadProblems.push_back (inst.name + ": cannot read zone sample " + z.file);
                        if (zAsset != nullptr)
                            snap->keepAudio.push_back (zAsset);
                        multiZones.push_back ({ z, std::move (zAsset) });
                    }
                    runtime->builtIn = std::make_unique<SamplerInstrument> (std::move (sample), inst.sampler, std::move (multiZones));
                }
                else if (inst.kind == model::InstrumentKind::soundfont)
                {
                    std::string error;
                    if (auto bank = openSoundFont (inst.soundFont, error))
                        runtime->builtIn = std::make_unique<SoundFontInstrument> (std::move (bank), inst.bank, inst.program);
                    else
                        loadProblems.push_back (inst.name + ": " + error);
                }
                else if (inst.kind == model::InstrumentKind::plugin)
                {
                    if (pluginBlocked)
                    {
                        const auto why = pluginLoadPolicy.blockReason (inst.pluginPath);
                        const auto msg = inst.name + ": " + (why.empty() ? std::string ("blocked") : why)
                                         + " — not loaded, settings preserved";
                        skippedPluginList.push_back (msg);
                        loadProblems.push_back (msg);
                    }
                    else
                    {
                        auto guardStage = [this, &inst] (const char* stage, auto&& fn)
                        {
                            if (pluginLoadPolicy.onBeforeStage)
                                pluginLoadPolicy.onBeforeStage ({ inst.pluginPath, inst.name, stage, pluginLoadPolicy.songName });
                            const juce::ScopeGuard clearStage { [this] { if (pluginLoadPolicy.onAfterStage) pluginLoadPolicy.onAfterStage(); } };
                            return fn();
                        };
                        std::string error;
                        bool usedSandbox = false;
                        runtime->plugin = guardStage ("load", [&]
                        {
                            return loadThirdPartyPlugin (pluginLoadPolicy, inst.pluginPath,
                                                         sampleRate > 0.0 ? sampleRate : 48000.0,
                                                         blockSize > 0 ? blockSize : 512, error,
                                                         PluginRole::instrument, usedSandbox);
                        });
                        runtime->pluginSandboxed = usedSandbox;
                        if (runtime->plugin == nullptr)
                            loadProblems.push_back (inst.name + ": " + error);
                        else
                        {
                            const auto problem = guardStage ("restoreState", [&] { return restoreState (*runtime->plugin, inst.pluginState); });
                            if (! problem.empty())
                                loadProblems.push_back (inst.name + ": plugin loaded, but " + problem);
                            if (sampleRate > 0.0)
                                guardStage ("prepare", [&] { runtime->prepare (sampleRate, blockSize); return 0; });
                        }
                    }
                }
                else if (inst.kind == model::InstrumentKind::synth)
                {
                    runtime->synthPatch = model::synthPatchOf (inst);
                    runtime->builtIn = createStudioSynth (runtime->synthPatch);
                }
                else if (inst.kind == model::InstrumentKind::plucked)
                {
                    runtime->pluckedSettings = inst.plucked;
                    runtime->builtIn = createPluckedInstrument (inst.plucked);
                }
                else if (inst.kind == model::InstrumentKind::mrInstrument)
                {
                    runtime->mrState = inst.mrInstrument ? *inst.mrInstrument
                                                         : model::instruments::defaultStateForFamily (inst.preset);
                    runtime->builtIn = createMrInstrument (runtime->mrState);
                }
                else if (inst.kind == model::InstrumentKind::drummer)
                {
                    runtime->drummerKit = inst.drummer ? *inst.drummer : model::drummer::makeKit ("empty");
                    auto pads = std::make_unique<DrummerInstrument> (runtime->drummerKit, drummerSoundsOf (runtime->drummerKit));
                    runtime->drummer = pads.get();
                    runtime->builtIn = std::move (pads);
                }
                else
                {
                    runtime->builtIn = createBuiltInInstrument (inst.kind, inst.preset);
                }

                if (sampleRate > 0.0 && inst.kind != model::InstrumentKind::plugin)
                    runtime->prepare (sampleRate, blockSize);
            }

            newInstruments[inst.id] = runtime;
            snap->keepInstruments.push_back (runtime);
            snap->instruments.push_back ({ inst.id, runtime.get(), validChannel (inst.mixerChannel),
                                           panGains (snap->panLaw, std::clamp (inst.volume, 0.0f, 2.0f), inst.pan),
                                           inst.muted || (anyInstrumentSolo && ! inst.solo), false,
                                           std::clamp (inst.midiChannel, 1, 16), {} });
            if (runtime->drummer != nullptr && inst.drummer)
                for (size_t p = 0; p < inst.drummer->pads.size() && p < static_cast<size_t> (model::drummer::padCount); ++p)
                    if (const auto out = inst.drummer->pads[p].output; out >= 0)
                        snap->instruments.back().padChannels[p] = static_cast<std::int16_t> (validChannel (out));
        }
        instrumentCache = std::move (newInstruments);

        // Delay compensation (ADR-0069): each channel's latency is what its running effects add;
        // every feed into a channel waits for the slowest one. Track delay comes on top.
        {
            // Latency is read fresh below, so a change a plugin reported before now is already in it.
            for (const auto& [id, fx] : effectCache)
                if (fx->plugin != nullptr)
                    (void) fx->plugin->takeLatencyChanged();
            for (const auto& [id, rt] : instrumentCache)
                if (rt->plugin != nullptr)
                    (void) rt->plugin->takeLatencyChanged();

            std::vector<int> latency (static_cast<size_t> (numMixer), 0);
            std::vector<std::vector<int>> effectLatencies (static_cast<size_t> (numMixer));
            for (int c = 0; c < numMixer; ++c)
            {
                effectLatencies[static_cast<size_t> (c)].assign (project.mixer[static_cast<size_t> (c)].effects.size(), 0);
                for (const auto& slot : snap->channels[static_cast<size_t> (c)].effects)
                {
                    if (slot.bypassed)
                        continue;
                    const auto& fx = *slot.runtime;
                    const auto l = fx.builtIn != nullptr ? fx.builtIn->latencySamples()
                                 : fx.plugin != nullptr && fx.prepared ? fx.plugin->info().latencySamples : 0;
                    const auto clamped = std::clamp (l, 0, maxCompensation);
                    latency[static_cast<size_t> (c)] += clamped;
                    if (slot.modelIndex < effectLatencies[static_cast<size_t> (c)].size())
                        effectLatencies[static_cast<size_t> (c)][slot.modelIndex] = clamped;
                }
            }
            // Plugin instruments that report latency play late: count the slowest one on each channel
            // like an effect on that channel, so everything meeting it later waits for it (audit H5).
            // Other sources on the same channel are not shifted against it.
            std::vector<int> instrumentLatency (static_cast<size_t> (numMixer), 0);
            for (const auto& slot : snap->instruments)
                if (slot.runtime->plugin != nullptr && slot.runtime->pluginPrepared && slot.channel >= 0 && slot.channel < numMixer)
                {
                    auto& most = instrumentLatency[static_cast<size_t> (slot.channel)];
                    most = std::max (most, std::clamp (slot.runtime->plugin->info().latencySamples, 0, maxCompensation));
                }
            for (int c = 0; c < numMixer; ++c)
                latency[static_cast<size_t> (c)] = std::min (latency[static_cast<size_t> (c)] + instrumentLatency[static_cast<size_t> (c)],
                                                             maxCompensation);
            // What the latencies were, so latencyChanged() can tell when to redo this.
            latencyBasis.clear();
            for (const auto& [id, fx] : effectCache)
                if (fx->builtIn != nullptr && ! fx->bypassed)
                    latencyBasis.emplace_back (fx.get(), fx->builtIn->latencySamples());
            const auto dc = model::routing::delayCompensation (routed, graph, latency, effectLatencies);
            latencyReport.fill (0);
            for (int c = 0; c < numMixer; ++c)
                latencyReport[static_cast<size_t> (c)] = latency[static_cast<size_t> (c)];
            masterLatency = std::min (dc.masterLatency, maxCompensation);

            std::map<std::array<int, 3>, std::shared_ptr<dsp::StereoDelay>> newDelays;
            auto lineFor = [&] (int c, int kind, int target, int needed) -> dsp::StereoDelay*
            {
                const std::array<int, 3> key { c, kind, target };
                auto found = delayCache.find (key);
                std::shared_ptr<dsp::StereoDelay> line;
                if (found != delayCache.end() && found->second->capacity() >= needed)
                    line = found->second;
                else
                {
                    line = std::make_shared<dsp::StereoDelay>();
                    int capacity = 64;
                    while (capacity < needed) capacity *= 2;
                    line->allocate (capacity);
                }
                newDelays[key] = line;
                snap->keepDelays.push_back (line);
                return line.get();
            };

            for (int c = 0; c < numMixer; ++c)
            {
                auto& state = snap->channels[static_cast<size_t> (c)];
                const auto inDelay = std::min (dc.arrival[static_cast<size_t> (c)], maxCompensation);
                if (inDelay > 0)
                {
                    state.inputDelay = inDelay;
                    state.inputLine = lineFor (c, 3, 0, inDelay);
                }
                const auto& scDelays = dc.sidechainDelay[static_cast<size_t> (c)];
                for (auto& slot : state.effects)
                    if (slot.sidechain > 0 && slot.modelIndex < scDelays.size() && scDelays[slot.modelIndex] > 0)
                    {
                        slot.sidechainDelay = std::min (scDelays[slot.modelIndex], maxCompensation);
                        slot.sidechainLine = lineFor (c, 4, static_cast<int> (slot.modelIndex), slot.sidechainDelay);
                    }
                if (c == 0)
                    continue;
                if (state.delayMs > 0.0f)
                    state.trackDelay = lineFor (c, 0, 0, static_cast<int> (std::ceil (model::MixerChannel::maxDelayMs * 0.001 * maxDelayRate)));
                const auto out = std::min (dc.outputDelay[static_cast<size_t> (c)], maxCompensation);
                if (out > 0 && state.directOut == 0)
                {
                    state.outputDelay = out;
                    state.outputLine = lineFor (c, 1, state.output, out);
                }
                // Sends: the snapshot kept only playing sends, so match them to the song's by target.
                const auto& songSends = project.mixer[static_cast<size_t> (c)].sends;
                const auto& delays = dc.sendDelay[static_cast<size_t> (c)];
                for (auto& sd : state.sends)
                    for (size_t i = 0; i < songSends.size() && i < delays.size(); ++i)
                        if (songSends[i].target == sd.target && delays[i] > 0)
                        {
                            sd.delay = std::min (delays[i], maxCompensation);
                            sd.line = lineFor (c, 2, sd.target, sd.delay);
                            break;
                        }
            }
            delayCache = std::move (newDelays);
        }

        // Events and audio clips
        auto runtimeFor = [&] (model::Id id) -> InstrumentRuntime*
        {
            const auto it = instrumentCache.find (id);
            return it != instrumentCache.end() ? it->second.get() : nullptr;
        };

        auto addNote = [&snap] (InstrumentRuntime* rt, double on, double off, int key, float velocity,
                                std::uint8_t releaseVelocity = 0, std::uint8_t channel = 0)
        {
            const auto k = static_cast<std::uint8_t> (std::clamp (key, 0, 127));
            snap->events.push_back ({ on, rt, 0x90, k, toMidiVelocity (velocity), channel });
            snap->events.push_back ({ off, rt, 0x80, k, releaseVelocity, channel });
        };

        // Per-note properties for the built-in synth and sampler (ADR-0068, NoteExpression.h).
        auto addExpression = [&snap] (InstrumentRuntime* rt, double at, expression::Type type, int key, int aux, int value)
        {
            snap->events.push_back ({ at, rt, 0xf0, static_cast<std::uint8_t> (std::clamp (key, 0, 127)), static_cast<std::uint8_t> (type), 0,
                                      static_cast<std::uint8_t> (std::clamp (aux, 0, 127)), static_cast<std::uint16_t> (std::clamp (value, 0, 16383)) });
        };
        auto expressive = [] (const InstrumentRuntime* rt)
        {
            return rt->builtIn != nullptr && (rt->kind == model::InstrumentKind::synth || rt->kind == model::InstrumentKind::sampler
                                              || rt->kind == model::InstrumentKind::drummer);
        };

        auto addControl = [&snap] (InstrumentRuntime* rt, double at, int lane, float value)
        {
            std::uint8_t status = 0, d1 = 0, d2 = 0;
            model::controlToMidi (lane, value, status, d1, d2);
            snap->events.push_back ({ at, rt, status, d1, d2 });
        };

        std::set<model::Id> frozenOnly;   // instruments played by frozen tracks
        // Articulation maps (ADR-0106): plugin instruments with a map get their notes through the map
        // once every clip is gathered, so switches follow the order of the whole song.
        struct Articulated
        {
            InstrumentRuntime* runtime = nullptr;
            const model::articulation::Map* map = nullptr;
            std::vector<model::articulation::NoteIn> notes;
            struct Expression { int tag; expression::Type type; int key, aux, value; };
            std::vector<Expression> expressions;
        };
        std::map<model::Id, Articulated> articulated;
        for (const auto& track : project.tracks)
        {
            if (! project.isTrackAudible (track))   // mute and track solo
                continue;

            // A frozen track plays its stems instead of its pattern clips (audio clips play as usual).
            bool frozen = project.playsFrozen (track);
            if (frozen)
            {
                for (const auto& stem : track.frozenStems)
                {
                    const auto it = assets.find (stem.file);
                    if (it == assets.end() || it->second == nullptr)
                    {
                        loadProblems.push_back (track.name + ": frozen audio is missing, so the track plays live");
                        frozen = false;
                        break;
                    }
                }
            }
            if (frozen)
                for (const auto& stem : track.frozenStems)
                {
                    const auto& asset = assets.at (stem.file);
                    Snapshot::AudioClipPlay play;
                    play.startBeat = std::max (0.0, stem.startBeat);
                    play.startSeconds = project.secondsAt (play.startBeat);
                    play.endBeat = project.beatAt (play.startSeconds + asset->lengthSeconds());
                    play.asset = asset.get();
                    play.channel = validChannel (stem.channel);
                    snap->audioClips.push_back (play);
                    snap->keepAudio.push_back (asset);
                }

            const auto crossfades = model::editing::autoCrossfades (track.clips);
            for (size_t clipIndex = 0; clipIndex < track.clips.size(); ++clipIndex)
            {
                const auto& clip = track.clips[clipIndex];
                if (clip.muted)
                    continue;   // the mute tool keeps a clip but silences it (ADR-0064)
                if (frozen && clip.kind == model::ClipKind::pattern)
                {
                    if (const auto* pattern = project.findPattern (clip.patternId))
                    {
                        for (const auto& [instrumentId, lane] : pattern->steps)
                            frozenOnly.insert (instrumentId);
                        for (const auto& [instrumentId, notes] : pattern->notes)
                            frozenOnly.insert (instrumentId);
                    }
                    continue;
                }

                const auto clipStart = clip.startBeat;
                const auto clipEnd = clip.startBeat + std::max (0.0, clip.lengthBeats);

                if (clip.kind == model::ClipKind::audio)
                {
                    const auto& effectiveFile = (activeAudition.clipId == clip.id && ! activeAudition.fileOverride.empty())
                                                    ? activeAudition.fileOverride
                                                    : clip.audioFile;
                    const auto it = assets.find (effectiveFile);
                    if (it == assets.end() || it->second == nullptr)
                    {
                        loadProblems.push_back (track.name + ": cannot read " + effectiveFile);
                        continue;
                    }
                    Snapshot::AudioClipPlay play;
                    play.startBeat = clipStart;
                    play.startSeconds = project.secondsAt (clipStart);
                    play.endBeat = clipEnd;
                    play.offsetSeconds = clip.audioOffsetSeconds;
                    play.gain = clip.gain;
                    play.fadeInBeats = clip.fadeInBeats;
                    play.fadeOutBeats = clip.fadeOutBeats;
                    play.fadeInShape = clip.fadeInShape;
                    play.fadeOutShape = clip.fadeOutShape;
                    play.crossfadeInBeats = crossfades[clipIndex].inBeats;
                    play.crossfadeOutBeats = crossfades[clipIndex].outBeats;
                    play.loop = clip.loop;
                    play.asset = it->second.get();
                    play.channel = validChannel (track.mixerChannel);
                    play.tailEndBeat = clipEnd;
                    if (! clip.effects.empty())
                    {
                        int totalLat = 0;
                        for (const auto& fx : clip.effects)
                        {
                            if (fx.bypassed)
                                continue;
                            if (const auto rtIt = effectCache.find (fx.id); rtIt != effectCache.end() && rtIt->second != nullptr && rtIt->second->builtIn != nullptr)
                            {
                                play.clipEffects.push_back (rtIt->second.get());
                                totalLat += std::max (0, rtIt->second->builtIn->latencySamples());
                            }
                        }
                        play.fxLatencySamples = totalLat;
                        if (! play.clipEffects.empty())
                        {
                            const double tailSec = std::clamp (clip.fxTailSeconds, 0.0, 12.0)
                                                   + (sampleRate > 0.0 ? static_cast<double> (totalLat) / sampleRate : 0.0);
                            play.tailEndBeat = clipEnd + project.beatsForSeconds (clipEnd, tailSec);
                        }
                    }
                    snap->audioClips.push_back (play);
                    snap->keepAudio.push_back (it->second);
                    continue;
                }

                const auto* pattern = project.findPattern (clip.patternId);
                if (pattern == nullptr || pattern->lengthBeats() <= 0.0)
                    continue;

                // A clip can start part-way into its pattern (after a split): pattern time
                // `offset` lines up with the clip start, and nothing before the start plays.
                const auto patternLength = pattern->lengthBeats();
                const auto offset = std::fmod (std::max (0.0, clip.patternOffsetBeats), patternLength);
                for (double repeat = clipStart - offset; repeat < clipEnd - 1.0e-9; repeat += patternLength)
                {
                    for (const auto& [instrumentId, lane] : pattern->steps)
                    {
                        auto* rt = runtimeFor (instrumentId);
                        if (rt == nullptr)
                            continue;
                        int stepKey = project.transpose != 0 && model::scale::isPitched (project, instrumentId)
                                                ? 60 + std::clamp (project.transpose, -model::Project::maxTranspose, model::Project::maxTranspose) : 60;
                        // Main swing (ADR-0075): every second step plays late, scaled by the channel's mix.
                        const auto* owner = project.findInstrument (instrumentId);
                        if (owner != nullptr && owner->drummer)
                            stepKey = model::drummer::stepNote (*owner->drummer);   // the kick pad
                        const auto swingMix = owner != nullptr ? static_cast<double> (owner->swingMix) : 1.0;
                        for (size_t s = 0; s < lane.size() && static_cast<int> (s) < pattern->lengthSteps; ++s)
                        {
                            if (lane[s] == 0)
                                continue;
                            const auto grid = repeat + static_cast<double> (s) * model::beatsPerStep;
                            if (grid >= clipEnd)
                                break;
                            if (grid < clipStart - 1.0e-9)
                                continue;
                            const auto on = grid + model::groove::stepDelayBeats (static_cast<int> (s), project.swing, swingMix);
                            if (on >= clipEnd)
                                continue;
                            addNote (rt, on, std::min (grid + model::beatsPerStep, clipEnd), stepKey, lane[s] / 127.0f);
                        }
                    }

                    for (const auto& [instrumentId, notes] : pattern->notes)
                    {
                        auto* rt = runtimeFor (instrumentId);
                        if (rt == nullptr)
                            continue;
                        const bool richVoices = expressive (rt);
                        // CLAP instruments that take CLAP notes get pan, fine pitch and mod X/Y as note expressions (ADR-0105).
                        const bool pluginExpressions = rt->plugin != nullptr && rt->pluginPrepared && rt->plugin->takesNoteExpressions();
                        // Song transpose (ADR-0074): pitched instruments only, never drums or audio.
                        const int shift = project.transpose != 0 && model::scale::isPitched (project, instrumentId)
                                              ? std::clamp (project.transpose, -model::Project::maxTranspose, model::Project::maxTranspose) : 0;
                        const auto tk = [shift] (int key) { return std::clamp (key + shift, 0, 127); };
                        Articulated* mapped = nullptr;
                        if (rt->plugin != nullptr)
                            if (const auto* owner = project.findInstrument (instrumentId); owner != nullptr && owner->articulationMap
                                && ! owner->articulationMap->articulations.empty())
                            {
                                mapped = &articulated[instrumentId];
                                mapped->runtime = rt;
                                mapped->map = &*owner->articulationMap;
                            }
                        for (const auto& rawNote : notes)
                        {
                            // Tablature techniques (ADR-0205) shape a copy; plain notes are used as they are.
                            const model::Note shaped = rawNote.tab.any() ? model::tab::shapedForPlayback (rawNote) : model::Note {};
                            const auto& note = rawNote.tab.any() ? shaped : rawNote;
                            const int tag = mapped != nullptr ? static_cast<int> (mapped->notes.size()) : -1;
                            auto express = [&] (double at, expression::Type type, int key, int aux, int value)
                            {
                                if (mapped != nullptr)
                                    mapped->expressions.push_back ({ tag, type, key, aux, value });
                                else
                                    addExpression (rt, at, type, key, aux, value);
                            };
                            if (note.startBeat >= patternLength || note.muted)
                                continue;
                            const auto on = repeat + note.startBeat;
                            if (on >= clipEnd || on < clipStart - 1.0e-9)
                                continue;
                            const auto off = std::min ({ on + std::max (0.01, note.lengthBeats), clipEnd, repeat + patternLength });
                            // Release velocity only when the note sets one, so songs from before schedule as they did.
                            const auto releaseVelocity = note.release != 0.5f ? toMidiVelocity (note.release) : std::uint8_t (0);  // NOLINT: exact default

                            if (richVoices && note.slide)
                            {
                                // A slide note makes no sound: the notes of its group sounding where it starts
                                // glide over its length, moving by the interval from the highest of them to it.
                                int top = -1;
                                std::vector<int> sounding;
                                for (const auto& other : notes)
                                    if (! other.slide && ! other.muted && other.group == note.group && other.startBeat < note.startBeat - 1.0e-9
                                        && other.startBeat + other.lengthBeats > note.startBeat + 1.0e-9)
                                    {
                                        sounding.push_back (tk (other.key));
                                        top = std::max (top, tk (other.key));
                                    }
                                const auto ms = static_cast<int> (std::lround (project.secondsBetween (on, on + note.lengthBeats) * 1000.0));
                                for (const auto key : sounding)
                                    addExpression (rt, on, expression::Type::glide, key, 64 + std::clamp (tk (note.key) - top, -64, 63), std::max (1, ms));
                                continue;
                            }
                            if ((richVoices || pluginExpressions) && hasNoteExpression (note))
                            {
                                if (note.pan != 0.5f)        express (on, expression::Type::pan, tk (note.key), 64, expression::toValue (note.pan));          // NOLINT
                                if (note.finePitch != 0.5f)  express (on, expression::Type::fine, tk (note.key), 64, expression::toValue (note.finePitch));   // NOLINT
                                if (note.modX != 0.5f)       express (on, expression::Type::modX, tk (note.key), 64, expression::toValue (note.modX));        // NOLINT
                                if (note.modY != 0.5f)       express (on, expression::Type::modY, tk (note.key), 64, expression::toValue (note.modY));        // NOLINT
                                if (richVoices && note.porta)
                                {
                                    // Glides in from the previous note of its group (the latest that starts before it).
                                    const model::Note* previous = nullptr;
                                    for (const auto& other : notes)
                                        if (! other.slide && other.group == note.group && other.startBeat < note.startBeat - 1.0e-9
                                            && (previous == nullptr || other.startBeat > previous->startBeat))
                                            previous = &other;
                                    if (previous != nullptr && previous->key != note.key)
                                    {
                                        const auto ms = static_cast<int> (std::lround (project.secondsBetween (on - 0.125, on) * 1000.0));
                                        express (on, expression::Type::porta, tk (note.key), 64 + std::clamp (tk (previous->key) - tk (note.key), -64, 63), std::max (1, ms));
                                    }
                                }
                            }
                            if (mapped != nullptr)
                            {
                                model::articulation::NoteIn in;
                                in.on = on;
                                in.off = off;
                                in.key = tk (note.key);
                                in.velocity = note.velocity;
                                in.releaseVelocity = releaseVelocity;
                                in.channel = static_cast<std::uint8_t> (note.group % model::noteGroups);
                                in.wanted = { note.articulation, note.articulationAddOns };
                                in.tag = tag;
                                mapped->notes.push_back (std::move (in));
                                continue;
                            }
                            addNote (rt, on, off, tk (note.key), note.velocity, releaseVelocity,
                                     rt->plugin != nullptr ? static_cast<std::uint8_t> (note.group % model::noteGroups) : std::uint8_t (0));
                        }
                    }

                    for (const auto& [instrumentId, lanes] : pattern->controls)
                    {
                        auto* rt = runtimeFor (instrumentId);
                        if (rt == nullptr)
                            continue;
                        const auto* owner = project.findInstrument (instrumentId);
                        const bool followsPrograms = owner != nullptr && owner->followProgramChanges;
                        for (const auto& [lane, points] : lanes)
                        {
                            if (points.empty() || lane < 0 || lane > model::lastControlLane
                                || (lane == model::programLane && ! followsPrograms))
                                continue;
                            // A clip that starts part-way into its pattern starts with the value in force there.
                            if (repeat < clipStart - 1.0e-9 && repeat + patternLength > clipStart + 1.0e-9)
                                addControl (rt, clipStart, lane, model::controlValueAt (points, clipStart - repeat, model::controllerDefault (lane)));
                            for (const auto& pt : points)
                            {
                                if (pt.beat >= patternLength)
                                    break;
                                const auto at = repeat + pt.beat;
                                if (at >= clipEnd)
                                    break;
                                if (at < clipStart - 1.0e-9)
                                    continue;
                                addControl (rt, at, lane, pt.value);
                            }
                        }
                    }
                }
            }
        }

        // Articulated notes: switches ahead of their notes, timing offsets, channels (ADR-0106)
        // + automatic bar-1 Articulation PDC Negative-Delay Lookahead (P2-3, ADR-0177).
        snap->keySwitchChases.clear();
        const auto bpsFn = [&project] (double beat) { return 1.0 / std::max (1.0e-6, project.secondsBetween (beat, beat + 1.0)); };
        std::vector<int> articulationLookaheadByChannel (static_cast<size_t> (numMixer), 0);
        for (auto& [id, a] : articulated)
        {
            const double preRollMs = model::articulation::requiredPreRollMs (*a.map, a.notes, project.articulationFallbacks, bpsFn);
            if (preRollMs > 0.0)
            {
                const auto* inst = project.findInstrument (id);
                if (inst != nullptr)
                {
                    const int ch = validChannel (inst->mixerChannel);
                    const double srNow = sampleRate > 0.0 ? sampleRate : 48000.0;
                    const int preRollSamples = std::clamp (static_cast<int> (std::llround (preRollMs * 0.001 * srNow)), 0, maxCompensation);
                    articulationLookaheadByChannel[static_cast<size_t> (ch)] = std::max (articulationLookaheadByChannel[static_cast<size_t> (ch)], preRollSamples);
                }
            }
            const auto rendered = model::articulation::render (*a.map, std::move (a.notes), project.articulationFallbacks, bpsFn, preRollMs);
            for (const auto& e : rendered.events)
            {
                const auto kind = static_cast<std::uint8_t> (e.status & 0xf0);
                snap->events.push_back ({ e.beat, a.runtime, kind, e.data1, e.data2, static_cast<std::uint8_t> (e.status & 0x0f) });
            }
            std::map<int, double> starts (rendered.starts.begin(), rendered.starts.end());
            for (const auto& x : a.expressions)
                if (const auto it = starts.find (x.tag); it != starts.end())
                    addExpression (a.runtime, it->second, x.type, x.key, x.aux, x.value);
            // Key switches are notes, which controller chasing does not resend: keep each state's
            // key switches so starting mid-song sends the ones in force there (ART-01).
            Snapshot::KeySwitchChase chase { a.runtime, {} };
            for (const auto& [beat, state] : rendered.checkpoints)
            {
                std::vector<std::array<std::uint8_t, 3>> keys;
                for (const auto& e : model::articulation::stateEvents (*a.map, state, beat, 0, project.articulationFallbacks))
                    if ((e.status & 0xf0) == 0x90)
                        keys.push_back ({ e.status, e.data1, e.data2 });
                chase.points.emplace_back (beat, std::move (keys));
            }
            if (! chase.points.empty())
                snap->keySwitchChases.push_back (std::move (chase));
        }

        // If any articulated channel required bar-1 negative-delay lookahead (P2-3, ADR-0177),
        // add it to that channel's reported PDC latency and recompute delay lines so all faster
        // tracks wait in exact phase with bar-1 slow-attack notes.
        bool anyArticLookahead = false;
        for (int c = 0; c < numMixer; ++c)
            if (articulationLookaheadByChannel[static_cast<size_t> (c)] > 0)
                anyArticLookahead = true;
        if (anyArticLookahead)
        {
            std::vector<int> adjLatency (static_cast<size_t> (numMixer), 0);
            std::vector<std::vector<int>> adjEffectLatencies (static_cast<size_t> (numMixer));
            for (int c = 0; c < numMixer; ++c)
            {
                adjLatency[static_cast<size_t> (c)] = std::min (
                    latencyReport[static_cast<size_t> (c)] + articulationLookaheadByChannel[static_cast<size_t> (c)],
                    maxCompensation);
                adjEffectLatencies[static_cast<size_t> (c)].assign (project.mixer[static_cast<size_t> (c)].effects.size(), 0);
                for (const auto& slot : snap->channels[static_cast<size_t> (c)].effects)
                {
                    if (slot.bypassed || slot.runtime == nullptr) continue;
                    const auto l = slot.runtime->builtIn != nullptr ? slot.runtime->builtIn->latencySamples()
                                 : slot.runtime->plugin != nullptr && slot.runtime->prepared ? slot.runtime->plugin->info().latencySamples : 0;
                    if (slot.modelIndex < adjEffectLatencies[static_cast<size_t> (c)].size())
                        adjEffectLatencies[static_cast<size_t> (c)][slot.modelIndex] = std::clamp (l, 0, maxCompensation);
                }
            }
            const auto dc = model::routing::delayCompensation (routed, graph, adjLatency, adjEffectLatencies);
            for (int c = 0; c < numMixer; ++c)
                latencyReport[static_cast<size_t> (c)] = adjLatency[static_cast<size_t> (c)];
            masterLatency = std::min (dc.masterLatency, maxCompensation);

            auto lineFor = [&] (int c, int kind, int target, int needed) -> dsp::StereoDelay*
            {
                const std::array<int, 3> key { c, kind, target };
                auto found = delayCache.find (key);
                std::shared_ptr<dsp::StereoDelay> line;
                if (found != delayCache.end() && found->second->capacity() >= needed)
                    line = found->second;
                else
                {
                    line = std::make_shared<dsp::StereoDelay>();
                    int capacity = 64;
                    while (capacity < needed) capacity *= 2;
                    line->allocate (capacity);
                    delayCache[key] = line;
                }
                snap->keepDelays.push_back (line);
                return line.get();
            };

            for (int c = 0; c < numMixer; ++c)
            {
                auto& state = snap->channels[static_cast<size_t> (c)];
                const auto inDelay = std::min (dc.arrival[static_cast<size_t> (c)], maxCompensation);
                state.inputDelay = inDelay;
                if (inDelay > 0)
                    state.inputLine = lineFor (c, 3, 0, inDelay);

                const auto& scDelays = dc.sidechainDelay[static_cast<size_t> (c)];
                for (auto& slot : state.effects)
                    if (slot.sidechain > 0 && slot.modelIndex < scDelays.size() && scDelays[slot.modelIndex] > 0)
                    {
                        slot.sidechainDelay = std::min (scDelays[slot.modelIndex], maxCompensation);
                        slot.sidechainLine = lineFor (c, 4, static_cast<int> (slot.modelIndex), slot.sidechainDelay);
                    }
                if (c == 0)
                    continue;
                const auto out = std::min (dc.outputDelay[static_cast<size_t> (c)], maxCompensation);
                state.outputDelay = (out > 0 && state.directOut == 0) ? out : 0;
                if (state.outputDelay > 0)
                    state.outputLine = lineFor (c, 1, state.output, state.outputDelay);

                const auto& songSends = project.mixer[static_cast<size_t> (c)].sends;
                const auto& delays = dc.sendDelay[static_cast<size_t> (c)];
                for (auto& sd : state.sends)
                    for (size_t i = 0; i < songSends.size() && i < delays.size(); ++i)
                        if (songSends[i].target == sd.target && delays[i] > 0)
                        {
                            sd.delay = std::min (delays[i], maxCompensation);
                            sd.line = lineFor (c, 2, sd.target, sd.delay);
                            break;
                        }
            }
        }

        // Instruments that only frozen tracks play have nothing to do: they sleep (saving
        // their CPU) and wake for previews and live MIDI.
        if (! frozenOnly.empty())
        {
            std::set<const InstrumentRuntime*> scheduled;
            for (const auto& e : snap->events)
                scheduled.insert (e.instrument);
            for (auto& slot : snap->instruments)
                slot.idle = frozenOnly.count (slot.id) != 0 && scheduled.count (slot.runtime) == 0;
        }

        // Cut groups (ADR-0065): a sampler note silences the other samplers of its group, by an
        // all-sound-off at the same moment (controllers sort before note-ons, so the new note stays).
        {
            std::map<int, std::vector<InstrumentRuntime*>> groups;
            for (const auto& [id, rt] : instrumentCache)
                if (rt->cutGroup > 0 && rt->builtIn != nullptr)
                    groups[rt->cutGroup].push_back (rt.get());
            if (! groups.empty())
            {
                std::vector<Snapshot::Event> cuts;
                for (const auto& e : snap->events)
                    if (e.status == 0x90 && e.instrument != nullptr && e.instrument->cutGroup > 0)
                        for (auto* other : groups[e.instrument->cutGroup])
                            if (other != e.instrument)
                                cuts.push_back ({ e.beat, other, 0xb0, 120, 0 });
                snap->events.insert (snap->events.end(), cuts.begin(), cuts.end());
            }
        }

        std::stable_sort (snap->events.begin(), snap->events.end(), [] (const auto& a, const auto& b)
        {
            if (a.beat != b.beat)  // NOLINT: exact ordering is intended
                return a.beat < b.beat;
            // Note-offs first, then controllers (a pedal or bend applies to the note that
            // starts with it), then note-ons.
            auto rank = [] (std::uint8_t status) { return status == 0x80 ? 0 : status == 0x90 ? 2 : 1; };
            return rank (a.status) < rank (b.status);
        });

        {
            std::map<const InstrumentRuntime*, Snapshot::InstrumentSlot*> slots;
            for (auto& slot : snap->instruments)
                slots[slot.runtime] = &slot;
            for (const auto& e : snap->events)
                if (e.status == 0xb0 || e.status == 0xe0 || e.status == 0xc0)
                {
                    snap->controlEvents.push_back (e);
                    if (const auto it = slots.find (e.instrument); it != slots.end())
                        it->second->controlLanes.set (e.status == 0xe0 ? static_cast<size_t> (model::pitchBendLane)
                                                      : e.status == 0xc0 ? static_cast<size_t> (model::programLane) : e.key);
                }
        }

        // FNV-1a over the schedule, so playback only releases notes when it changed.
        std::uint64_t hash = 1469598103934665603ull;
        auto mix = [&hash] (std::uint64_t v) { hash = (hash ^ v) * 1099511628211ull; };
        for (const auto& e : snap->events)
        {
            std::uint64_t bits = 0;
            std::memcpy (&bits, &e.beat, sizeof (bits));
            mix (bits);
            mix (reinterpret_cast<std::uintptr_t> (e.instrument));
            mix (static_cast<std::uint64_t> (e.status) << 16 | static_cast<std::uint64_t> (e.key) << 8 | e.velocity);
            if (e.channel != 0 || e.aux != 0 || e.value != 0)   // only when set: older schedules hash as before
                mix (static_cast<std::uint64_t> (e.channel) << 32 | static_cast<std::uint64_t> (e.aux) << 16 | e.value);
        }
        snap->eventsHash = hash;

        // Keep only audio still in use.
        for (auto it = audioCache.begin(); it != audioCache.end();)
            it = assets.count (it->first) != 0 ? std::next (it) : audioCache.erase (it);
        {
            std::int64_t bytes = 0, streamed = 0;
            for (const auto& [path, asset] : audioCache)
                if (asset != nullptr)
                {
                    const auto samples = static_cast<std::int64_t> (asset->buffer.getNumChannels()) * asset->buffer.getNumSamples() * static_cast<std::int64_t> (sizeof (float));
                    const auto peakBytes = static_cast<std::int64_t> ((asset->channelPeaks[0].size() + asset->channelPeaks[1].size())
                                                                      * sizeof (AudioAsset::PeakStats));
                    bytes += peakBytes + (asset->streamedBytes > 0 ? 0 : samples);
                    streamed += asset->streamedBytes;
                }
            audioBytes.store (bytes, std::memory_order_relaxed);
            streamedTotal.store (streamed, std::memory_order_relaxed);
        }

        // Read-ahead plan for the clips that play from disk.
        {
            std::map<const AudioAsset*, std::shared_ptr<const AudioAsset>> owners;
            for (const auto& [path, asset] : assets)
                if (asset != nullptr && asset->streamedBytes > 0)
                    owners[asset.get()] = asset;
            PrefetchPlan plan;
            plan.bpm = project.bpm;
            plan.tempo = project.tempoPoints;
            for (const auto& clip : snap->audioClips)
                if (const auto it = owners.find (clip.asset); it != owners.end())
                    plan.clips.push_back ({ it->second, clip.startSeconds, project.secondsAt (clip.endBeat), clip.offsetSeconds, clip.loop });
            const bool any = ! plan.clips.empty();
            {
                const std::lock_guard prefetchLock (prefetchMutex);
                prefetchPlan = std::move (plan);
            }
            if (any && prefetcher == nullptr)
            {
                prefetcher = std::make_unique<Prefetcher> (*this);
                prefetcher->startThread (juce::Thread::Priority::high);
            }
            // Warm the first window around the playhead before publishing, so starting playback
            // right after load does not take cold mmap page-faults on the audio thread.
            if (any)
                prefetchOnce();
        }

        // Publish
        if (liveSendGain != nullptr && liveSendDirty.exchange (false, std::memory_order_relaxed))
            for (auto& g : *liveSendGain)
                g.store (-1.0f, std::memory_order_relaxed);
        snapshotBuildCounter.fetch_add (1, std::memory_order_relaxed);
        auto previous = std::move (owned);
        owned = std::move (snap);
        current.store (owned.get(), std::memory_order_release);
        if (previous != nullptr)
            retired.emplace_back (std::move (previous), blocksDone.load());

        // Collect inline (lock already held).
        const auto done = blocksDone.load();
        const auto deviceRunning = sampleRate > 0.0;
        retired.erase (std::remove_if (retired.begin(), retired.end(), [&] (const auto& r)
                       { return ! deviceRunning || done >= r.second + 2; }),
                       retired.end());
    }

    void ProjectPlayer::setPitchTuneAudition (PitchTuneAudition audition)
    {
        const std::lock_guard lock (runtimeMutex);
        pitchAudition = std::move (audition);
    }

    void ProjectPlayer::clearPitchTuneAudition()
    {
        const std::lock_guard lock (runtimeMutex);
        pitchAudition = {};
    }

    ProjectPlayer::PitchTuneAudition ProjectPlayer::pitchTuneAudition() const
    {
        const std::lock_guard lock (runtimeMutex);
        return pitchAudition;
    }

    void ProjectPlayer::setVocalRiderPreview (VocalRiderPreview previewIn)
    {
        const std::lock_guard lock (runtimeMutex);
        riderPreview = std::move (previewIn);
    }

    void ProjectPlayer::clearVocalRiderPreview()
    {
        const std::lock_guard lock (runtimeMutex);
        riderPreview = {};
    }

    ProjectPlayer::VocalRiderPreview ProjectPlayer::vocalRiderPreview() const
    {
        const std::lock_guard lock (runtimeMutex);
        return riderPreview;
    }

    bool ProjectPlayer::latencyChanged()
    {
        const std::lock_guard lock (runtimeMutex);
        bool changed = false;
        for (const auto& [id, fx] : effectCache)
            if (fx->plugin != nullptr && fx->plugin->takeLatencyChanged())
                changed = true;
        for (const auto& [id, rt] : instrumentCache)
            if (rt->plugin != nullptr && rt->plugin->takeLatencyChanged())
                changed = true;
        for (const auto& [fx, latency] : latencyBasis)
            if (fx->builtIn != nullptr && fx->builtIn->latencySamples() != latency)
                changed = true;
        return changed;
    }

    void ProjectPlayer::collectGarbage()
    {
        const std::lock_guard lock (runtimeMutex);
        const auto done = blocksDone.load();
        const auto deviceRunning = sampleRate > 0.0;
        retired.erase (std::remove_if (retired.begin(), retired.end(), [&] (const auto& r)
                       { return ! deviceRunning || done >= r.second + 2; }),
                       retired.end());
        retiredRecordings.erase (std::remove_if (retiredRecordings.begin(), retiredRecordings.end(), [&] (const auto& r)
                                 { return ! deviceRunning || done >= r.second + 2; }),
                                 retiredRecordings.end());
        retiredPreviews.erase (std::remove_if (retiredPreviews.begin(), retiredPreviews.end(), [&] (const auto& r)
                               { return ! deviceRunning || done >= r.second + 2; }),
                               retiredPreviews.end());
    }

    // ---------------------------------------------------------------------------------
    // Browser preview (ADR-0066)

    void ProjectPlayer::retirePreviewLocked()
    {
        if (ownedPreview != nullptr)
            retiredPreviews.emplace_back (std::move (ownedPreview), blocksDone.load());
    }

    void ProjectPlayer::previewAudio (std::shared_ptr<const AudioAsset> asset, double maxSeconds, float gain)
    {
        if (asset == nullptr || asset->buffer.getNumSamples() == 0)
        {
            stopPreviewAudio();
            return;
        }
        auto next = std::make_unique<AudioPreview>();
        const auto frames = static_cast<double> (asset->buffer.getNumSamples());
        next->endFrame = maxSeconds > 0.0 ? std::min (frames, maxSeconds * asset->sampleRate) : frames;
        next->gain = juce::jlimit (0.0f, 1.0f, gain);
        next->asset = std::move (asset);

        const std::lock_guard lock (runtimeMutex);
        // Publish first, then retire the old one with the block count after the swap: retiring first
        // stamped it too early, so a stall between the two lines let it be freed while the audio
        // thread still played it (audit H3). Same order as setProject().
        preview.store (next.get(), std::memory_order_release);
        previewSounding.store (true);
        retirePreviewLocked();
        ownedPreview = std::move (next);
    }

    void ProjectPlayer::stopPreviewAudio()
    {
        preview.store (nullptr, std::memory_order_release);
        previewSounding.store (false);
        const std::lock_guard lock (runtimeMutex);
        retirePreviewLocked();
    }

    void ProjectPlayer::renderPreview (float* const* outputs, int numOutputs, int numSamples) noexcept
    {
        auto* p = preview.load (std::memory_order_acquire);
        if (p != previewSeen)
        {
            previewSeen = p;
            previewPos = 0.0;
        }
        if (p == nullptr || sampleRate <= 0.0 || outputs == nullptr || numOutputs <= 0)
            return;
        if (previewPos >= p->endFrame)
        {
            previewSounding.store (false, std::memory_order_relaxed);
            return;
        }

        const auto& buffer = p->asset->buffer;
        const auto srcChannels = buffer.getNumChannels();
        const auto lastFrame = buffer.getNumSamples() - 1;
        const auto step = p->asset->sampleRate / sampleRate;
        const auto fadeFrames = 0.010 * p->asset->sampleRate;
        const bool fadeAtEnd = p->endFrame < buffer.getNumSamples();   // cut short: fade, don't click
        const auto outPairs = std::min (numOutputs, 2);
        for (int i = 0; i < numSamples && previewPos < p->endFrame; ++i, previewPos += step)
        {
            const auto i0 = std::min (static_cast<int> (previewPos), lastFrame);
            const auto i1 = std::min (i0 + 1, lastFrame);
            const auto frac = static_cast<float> (previewPos - i0);
            auto g = p->gain;
            if (fadeAtEnd && p->endFrame - previewPos < fadeFrames)
                g *= static_cast<float> ((p->endFrame - previewPos) / fadeFrames);
            for (int ch = 0; ch < outPairs; ++ch)
            {
                if (outputs[ch] == nullptr)
                    continue;
                const auto* src = buffer.getReadPointer (std::min (ch, srcChannels - 1));
                outputs[ch][i] += g * (src[i0] + frac * (src[i1] - src[i0]));
            }
        }
        if (previewPos >= p->endFrame)
            previewSounding.store (false, std::memory_order_relaxed);
    }

    // ---------------------------------------------------------------------------------
    void ProjectPlayer::recordTranslateSpan (int sampleOffset, int numSamples, double startSeconds, bool isPlaying) noexcept
    {
        if (numSamples <= 0)
            return;
        if (translateSpanCount > 0)
        {
            auto& prev = translateSpans[static_cast<std::size_t> (translateSpanCount - 1)];
            if (prev.playing == isPlaying && prev.sampleOffset + prev.numSamples == sampleOffset)
            {
                const double expectedSec = prev.playing && sampleRate > 0.0
                                               ? prev.startSeconds + static_cast<double> (prev.numSamples) / sampleRate
                                               : prev.startSeconds;
                if (std::abs (expectedSec - startSeconds) < 1.0e-7)
                {
                    prev.numSamples += numSamples;
                    return;
                }
            }
        }
        if (translateSpanCount < dsp::translateMaxBlockSpans)
        {
            auto& sp = translateSpans[static_cast<std::size_t> (translateSpanCount++)];
            sp.sampleOffset = sampleOffset;
            sp.numSamples = numSamples;
            sp.startSeconds = startSeconds;
            sp.playing = isPlaying;
        }
    }

    // Audio thread

    void ProjectPlayer::process (float* const* outputs, int numOutputs, int numSamples, const juce::MidiBuffer& liveMidi,
                                 const float* const* inputs, int numInputs) noexcept
    {
        // Flush denormals to zero for the whole block: filter, reverb and envelope tails decaying
        // towards silence otherwise cost many times the CPU on x86 (audit H1). Offline renders
        // (export, freeze, bounce) come through here too.
        const juce::ScopedNoDenormals noDenormals;
        blockFaulted = false;
        translateSpanCount = 0;
        auto* snap = current.load (std::memory_order_acquire);
        translateDirectOutMask = (snap != nullptr) ? snap->directOutPairMask : 0u;
        deviceOutputs.store (numOutputs, std::memory_order_relaxed);
        blockInputs = inputs;
        blockNumInputs = inputs != nullptr ? numInputs : 0;
        const juce::ScopeGuard forgetInputs { [this] { blockInputs = nullptr; blockNumInputs = 0; } };

        if (snap != nullptr && blockSize > 0 && numOutputs > 0 && outputs != nullptr && buses[0].getNumSamples() >= blockSize)
        {
            // Releasing held notes when the schedule changed avoids notes that hang
            // because their note-off was edited away. Mixer-only edits keep notes ringing.
            // Only the hash is kept between blocks: the snapshot it came from may be freed once this
            // thread moves on, so it must never be read again (audit C1).
            const bool scheduleChanged = haveLastEventsHash && lastEventsHash != snap->eventsHash;
            lastEventsHash = snap->eventsHash;
            haveLastEventsHash = true;

            for (int offset = 0, n = 0; offset < numSamples; offset += n)
            {
                n = std::min (blockSize, numSamples - offset);
                // Slice into 32-sample sub-blocks (~0.67 ms @ 48 kHz) when automation lanes are active
                // so volume, pan and effect parameter automation stays zipper-free (ADR-0127, audit H2).
                if (playing.load() && ! snap->automation.empty() && countIn.load() <= 0.0)
                    n = std::min (n, 32);
                if (playing.load() && ! snap->tempoPoints.empty() && countIn.load() <= 0.0)
                {
                    // Cut the chunk at the next tempo change (and at the loop end, so the
                    // wrapped part starts a chunk of its own at the loop start's tempo).
                    const auto at = playhead.load();
                    const auto beatsPerSample = snap->tempoAt (at) / 60.0 / sampleRate;
                    auto until = model::tempo::nextChangeAfter (snap->tempoPoints, at);
                    if (snap->loop && at < snap->loopEnd)
                        until = std::min (until, snap->loopEnd);
                    if (std::isfinite (until))
                    {
                        const auto samples = static_cast<int> (std::ceil ((until - at) / beatsPerSample - 1.0e-9));
                        if (samples > 0 && samples < n)
                            n = samples;
                    }
                }

                for (auto& slot : snap->instruments)
                    slot.runtime->midi.clear();

                if (offset == 0 && scheduleChanged)
                    releaseHeldNotes (*snap);

                // Every chunk gets the live MIDI; each takes the events that fall inside it (audit M2).
                renderChunk (*snap, outputs, numOutputs, offset, n, &liveMidi, numSamples);
            }
        }

        renderPreview (outputs, numOutputs, numSamples);

        // Final output safety guard (audit C2 / ADR-0121): never send NaN, Inf or extreme blow-ups
        // to the device or export. Clamped just below OutputGuard::runawayLevel so faults caught
        // here are reported once via outputFaults() without double-counting in OutputGuard.
        if (outputs != nullptr && numOutputs > 0 && numSamples > 0)
        {
            constexpr float ceiling = 15.8489f;   // +24 dBFS: preserves full float headroom
            for (int ch = 0; ch < numOutputs; ++ch)
            {
                if (auto* out = outputs[ch])
                    for (int i = 0; i < numSamples; ++i)
                    {
                        const auto s = out[i];
                        if (! std::isfinite (s))
                        {
                            out[i] = 0.0f;
                            blockFaulted = true;
                        }
                        else if (s > ceiling)
                        {
                            out[i] = ceiling;
                            blockFaulted = true;
                        }
                        else if (s < -ceiling)
                        {
                            out[i] = -ceiling;
                            blockFaulted = true;
                        }
                    }
            }
        }
        if (blockFaulted && ! inFaultEpisode)
            guardFaults.fetch_add (1, std::memory_order_relaxed);
        inFaultEpisode = blockFaulted;

        samplesDone.fetch_add (static_cast<std::uint64_t> (std::max (0, numSamples)), std::memory_order_relaxed);
        blocksDone.fetch_add (1);
    }

    // ---------------------------------------------------------------------------------
    // Looper, message thread

    namespace
    {
        bool validPad (int pad) noexcept { return pad >= 0 && pad < model::Looper::numPads; }
    }

    void ProjectPlayer::looperLaunch (int pad) noexcept
    {
        if (! validPad (pad))
            return;
        auto& state = padStates[static_cast<size_t> (pad)];
        auto expected = static_cast<int> (PadState::stopped);
        if (! state.compare_exchange_strong (expected, static_cast<int> (PadState::queuedPlay)))
        {
            expected = static_cast<int> (PadState::queuedStop);
            state.compare_exchange_strong (expected, static_cast<int> (PadState::playing));
        }
    }

    void ProjectPlayer::looperStop (int pad) noexcept
    {
        if (! validPad (pad))
            return;
        auto& state = padStates[static_cast<size_t> (pad)];
        auto expected = static_cast<int> (PadState::playing);
        if (! state.compare_exchange_strong (expected, static_cast<int> (PadState::queuedStop)))
        {
            expected = static_cast<int> (PadState::queuedPlay);
            state.compare_exchange_strong (expected, static_cast<int> (PadState::stopped));
        }
    }

    void ProjectPlayer::looperStopAll() noexcept
    {
        for (int pad = 0; pad < numPads; ++pad)
            looperStop (pad);
    }

    ProjectPlayer::PadState ProjectPlayer::looperPadState (int pad) const noexcept
    {
        return validPad (pad) ? static_cast<PadState> (padStates[static_cast<size_t> (pad)].load()) : PadState::stopped;
    }

    float ProjectPlayer::looperPadProgress (int pad) const noexcept
    {
        return validPad (pad) ? padProgress[static_cast<size_t> (pad)].load (std::memory_order_relaxed) : 0.0f;
    }

    bool ProjectPlayer::looperRecord (int pad, double lengthBeats, int latencySamples, LoopRecordStart start)
    {
        if (! validPad (pad) || sampleRate <= 0.0 || ownedRecording != nullptr)
            return false;
        if (lengthBeats > 0.0)
        {
            nextRecordStart = start;   // applied before the recording is published
            const auto ok = looperRecord (pad, lengthBeats, latencySamples, nullptr);
            nextRecordStart = {};
            return ok;
        }
        else
        {
            const auto* snap = owned.get();
            const auto bpm = snap != nullptr ? snap->bpm : 120.0;
            const auto barBeats = snap != nullptr ? snap->beatsPerBar : 4.0;
            auto rec = std::make_unique<LoopRecording>();
            rec->pad = pad;
            rec->open = true;
            rec->bpm = bpm;
            rec->rate = sampleRate;
            rec->latency = std::clamp (latencySamples, 0, static_cast<int> (sampleRate));
            rec->capacityBeats = 2.0 * model::Looper::maxRecordBars * barBeats;
            rec->capacity = static_cast<int> (std::ceil (rec->capacityBeats * 60.0 / bpm * sampleRate)) + 2;
            if (rec->capacity > static_cast<int> (sampleRate * 600.0))
            {
                rec->capacity = static_cast<int> (sampleRate * 600.0);
                rec->capacityBeats = std::floor ((rec->capacity - 2) / sampleRate * bpm / 60.0 / barBeats) * barBeats;
            }
            rec->buffer.setSize (2, rec->latency + rec->capacity);
            rec->buffer.clear();
            rec->atOnce = start.atOnce;
            rec->countInBeats = std::max (0.0, start.countInBeats);
            ownedRecording = std::move (rec);
        }
        loopRecording.store (ownedRecording.get(), std::memory_order_release);
        return true;
    }

    void ProjectPlayer::looperCloseRecording() noexcept
    {
        if (auto* rec = ownedRecording.get(); rec != nullptr && rec->open)
            rec->closeRequested.store (true);
    }

    bool ProjectPlayer::looperRecordIsOpen() const noexcept
    {
        const auto* rec = ownedRecording.get();
        return rec != nullptr && rec->open && rec->lengthSamples == 0 && ! rec->closeRequested.load();
    }

    double ProjectPlayer::looperRecordStartBeat() const noexcept
    {
        const auto* rec = ownedRecording.get();
        return rec != nullptr ? rec->startBeat.load() : 0.0;
    }

    void ProjectPlayer::takeLooperEvents (std::vector<LooperEvent>& out)
    {
        const auto ready = looperEventFifo.getNumReady();
        if (ready <= 0)
            return;
        const auto scope = looperEventFifo.read (ready);
        for (int i = 0; i < scope.blockSize1; ++i) out.push_back (looperEvents[static_cast<size_t> (scope.startIndex1 + i)]);
        for (int i = 0; i < scope.blockSize2; ++i) out.push_back (looperEvents[static_cast<size_t> (scope.startIndex2 + i)]);
    }

    bool ProjectPlayer::looperRecord (int pad, double lengthBeats, int latencySamples, std::shared_ptr<const AudioAsset> overdubBase)
    {
        if (! validPad (pad) || ! (lengthBeats > 0.0) || sampleRate <= 0.0)
            return false;
        if (ownedRecording != nullptr)
            return false;

        const auto* snap = owned.get();
        const auto bpm = snap != nullptr ? snap->bpm : 120.0;
        auto rec = std::make_unique<LoopRecording>();
        rec->pad = pad;
        rec->overdub = overdubBase != nullptr;
        rec->lengthBeats = lengthBeats;
        rec->bpm = bpm;
        rec->latency = std::clamp (latencySamples, 0, static_cast<int> (sampleRate));   // at most a second
        rec->lengthSamples = static_cast<int> (std::llround (lengthBeats * 60.0 / bpm * sampleRate));
        rec->rate = sampleRate;
        if (rec->lengthSamples < 2 || rec->lengthSamples > static_cast<int> (sampleRate * 600.0))
            return false;
        rec->buffer.setSize (2, rec->total());
        rec->buffer.clear();

        if (overdubBase != nullptr && overdubBase->buffer.getNumSamples() > 1)
        {
            // Lay the old loop in, stretched to the new length, so the input adds onto it.
            const auto& src = overdubBase->buffer;
            const auto frames = src.getNumSamples();
            const auto* srcL = src.getReadPointer (0);
            const auto* srcR = src.getReadPointer (std::min (1, src.getNumChannels() - 1));
            auto* outL = rec->buffer.getWritePointer (0, rec->latency);
            auto* outR = rec->buffer.getWritePointer (1, rec->latency);
            const auto step = static_cast<double> (frames) / rec->lengthSamples;
            for (int i = 0; i < rec->lengthSamples; ++i)
            {
                const auto pos = i * step;
                const auto i0 = std::min (static_cast<int> (pos), frames - 1);
                const auto i1 = std::min (i0 + 1, frames - 1);
                const auto frac = static_cast<float> (pos - i0);
                outL[i] = srcL[i0] + frac * (srcL[i1] - srcL[i0]);
                outR[i] = srcR[i0] + frac * (srcR[i1] - srcR[i0]);
            }
        }

        if (! rec->overdub)
        {
            rec->atOnce = nextRecordStart.atOnce;
            rec->countInBeats = std::max (0.0, nextRecordStart.countInBeats);
        }
        ownedRecording = std::move (rec);
        loopRecording.store (ownedRecording.get(), std::memory_order_release);
        return true;
    }

    void ProjectPlayer::looperCancelRecording() noexcept
    {
        if (auto* rec = ownedRecording.get())
            if (rec->advance (LoopRecordPhase::armed, LoopRecordPhase::cancelled)
                || rec->advance (LoopRecordPhase::recording, LoopRecordPhase::cancelled))
                if (! rec->overdub)
                    padStates[static_cast<size_t> (rec->pad)].store (static_cast<int> (PadState::stopped));
    }

    ProjectPlayer::LoopRecordPhase ProjectPlayer::looperRecordPhase() const noexcept
    {
        const auto* rec = ownedRecording.get();
        return rec != nullptr ? rec->state() : LoopRecordPhase::none;
    }

    int ProjectPlayer::looperRecordPad() const noexcept
    {
        const auto* rec = ownedRecording.get();
        return rec != nullptr ? rec->pad : -1;
    }

    bool ProjectPlayer::looperRecordIsOverdub() const noexcept
    {
        const auto* rec = ownedRecording.get();
        return rec != nullptr && rec->overdub;
    }

    float ProjectPlayer::looperRecordProgress() const noexcept
    {
        const auto* rec = ownedRecording.get();
        if (rec == nullptr || rec->state() == LoopRecordPhase::armed)
            return 0.0f;
        if (rec->open && rec->lengthSamples == 0)
        {
            // Open length: the position in the current bar.
            const auto* snap = owned.get();
            const auto barBeats = snap != nullptr ? snap->beatsPerBar : 4.0;
            const auto beats = rec->written.load() / rec->rate * rec->bpm / 60.0;
            return static_cast<float> (std::fmod (beats, barBeats) / barBeats);
        }
        return std::clamp (static_cast<float> (rec->written.load()) / static_cast<float> (std::max (1, rec->total())), 0.0f, 1.0f);
    }

    bool ProjectPlayer::copyFinishedLoop (int& pad, double& lengthBeats, juce::AudioBuffer<float>& out, double& rate) const
    {
        const auto* rec = ownedRecording.get();
        if (rec == nullptr || rec->state() != LoopRecordPhase::done)
            return false;
        pad = rec->pad;
        lengthBeats = rec->lengthBeats;
        rate = rec->rate;
        out.setSize (2, rec->lengthSamples);
        for (int ch = 0; ch < 2; ++ch)
            out.copyFrom (ch, 0, rec->buffer, ch, rec->latency, rec->lengthSamples);
        return true;
    }

    void ProjectPlayer::looperReleaseRecording()
    {
        if (ownedRecording == nullptr)
            return;
        loopRecording.store (nullptr, std::memory_order_release);
        const std::lock_guard lock (runtimeMutex);
        // The audio thread may still be reading it: free it once it has moved on.
        if (sampleRate > 0.0)
            retiredRecordings.emplace_back (std::move (ownedRecording), blocksDone.load());
        ownedRecording.reset();
    }

    void ProjectPlayer::setMidiCapture (bool on) noexcept
    {
        if (on)
        {
            std::vector<CapturedMidi> stale;
            takeCapturedMidi (stale);
            loopWraps.store (0);
        }
        capturing.store (on);
    }

    void ProjectPlayer::takeCapturedMidi (std::vector<CapturedMidi>& out)
    {
        const auto ready = captureFifo.getNumReady();
        if (ready <= 0)
            return;
        const auto scope = captureFifo.read (ready);
        for (int i = 0; i < scope.blockSize1; ++i) out.push_back (captured[static_cast<size_t> (scope.startIndex1 + i)]);
        for (int i = 0; i < scope.blockSize2; ++i) out.push_back (captured[static_cast<size_t> (scope.startIndex2 + i)]);
    }

    void ProjectPlayer::takeLoggedMidi (std::vector<LoggedMidi>& out)
    {
        const auto ready = logFifo.getNumReady();
        if (ready <= 0)
            return;
        const auto scope = logFifo.read (ready);
        for (int i = 0; i < scope.blockSize1; ++i) out.push_back (logged[static_cast<size_t> (scope.startIndex1 + i)]);
        for (int i = 0; i < scope.blockSize2; ++i) out.push_back (logged[static_cast<size_t> (scope.startIndex2 + i)]);
    }

    void ProjectPlayer::setNoteTap (bool on) noexcept
    {
        if (on)
        {
            std::vector<TappedNote> stale;
            takeTappedNotes (stale);
        }
        tapping.store (on);
    }

    void ProjectPlayer::takeTappedNotes (std::vector<TappedNote>& out)
    {
        const auto ready = tapFifo.getNumReady();
        if (ready <= 0)
            return;
        const auto scope = tapFifo.read (ready);
        for (int i = 0; i < scope.blockSize1; ++i) out.push_back (tapped[static_cast<size_t> (scope.startIndex1 + i)]);
        for (int i = 0; i < scope.blockSize2; ++i) out.push_back (tapped[static_cast<size_t> (scope.startIndex2 + i)]);
    }

    void ProjectPlayer::releaseHeldNotes (Snapshot& snap) noexcept
    {
        for (auto& slot : snap.instruments)
        {
            auto& rt = *slot.runtime;
            if (rt.held.any())
                rt.held.releaseAll (rt.midi, 0);
        }
    }

    void ProjectPlayer::chaseControllers (Snapshot& snap, double beat, int sampleOffset, bool defaultsOnly) noexcept
    {
        if (! defaultsOnly)
        {
            // Articulation key switches in force at `beat`: the last change at or before it, or the
            // first one when playback starts before any (ART-01). Sent as a short on and off.
            const auto pos = std::clamp (sampleOffset, 0, std::max (0, blockSize - 1));
            for (const auto& chase : snap.keySwitchChases)
            {
                const auto* point = &chase.points.front();
                for (const auto& p : chase.points)
                    if (p.first <= beat + 1.0e-9)
                        point = &p;
                for (const auto& k : point->second)
                {
                    const std::uint8_t on[3] { k[0], k[1], k[2] }, off[3] { static_cast<std::uint8_t> (0x80 | (k[0] & 0x0f)), k[1], 0 };
                    chase.instrument->midi.addEvent (on, 3, pos);
                    chase.instrument->midi.addEvent (off, 3, pos);
                }
            }
        }
        if (snap.controlEvents.empty())
            return;
        for (auto& slot : snap.instruments)
            slot.runtime->chase.fill (-1);
        if (! defaultsOnly)
            for (const auto& e : snap.controlEvents)
            {
                if (e.beat >= beat)
                    break;
                if (e.status == 0xe0)
                    e.instrument->chase[model::pitchBendLane] = static_cast<std::int16_t> (e.velocity << 7 | e.key);
                else if (e.status == 0xc0)
                    e.instrument->chase[model::programLane] = e.key;
                else
                    e.instrument->chase[e.key] = e.velocity;
            }

        const auto pos = std::clamp (sampleOffset, 0, std::max (0, blockSize - 1));
        for (auto& slot : snap.instruments)
        {
            if (slot.controlLanes.none())
                continue;
            auto& rt = *slot.runtime;
            for (int lane = 0; lane <= model::lastControlLane; ++lane)
            {
                if (! slot.controlLanes.test (static_cast<size_t> (lane)))
                    continue;
                std::uint8_t data[3] {};
                const auto v = rt.chase[static_cast<size_t> (lane)];
                if (lane == model::programLane)
                {
                    // Before its first program change the instrument plays its own sound.
                    const std::uint8_t pc[2] { 0xc0, static_cast<std::uint8_t> (v < 0 ? std::clamp (rt.program, 0, 127) : v) };
                    rt.midi.addEvent (pc, 2, pos);
                    continue;
                }
                if (v < 0)
                    model::controlToMidi (lane, model::controllerDefault (lane), data[0], data[1], data[2]);
                else if (lane == model::pitchBendLane)
                    data[0] = 0xe0, data[1] = static_cast<std::uint8_t> (v & 0x7f), data[2] = static_cast<std::uint8_t> ((v >> 7) & 0x7f);
                else
                    data[0] = 0xb0, data[1] = static_cast<std::uint8_t> (lane), data[2] = static_cast<std::uint8_t> (v);
                rt.midi.addEvent (data, 3, pos);
            }
        }
    }

    void ProjectPlayer::renderChunk (Snapshot& snap, float* const* outputs, int numOutputs, int offset, int n,
                                     const juce::MidiBuffer* liveMidi, int blockSamples) noexcept
    {
        // Where a live MIDI event lands in this chunk, or -1 when it belongs to another chunk of the
        // block. Events outside the block are kept at its first or last sample.
        const auto liveAt = [offset, n, blockSamples] (const juce::MidiMessageMetadata& meta) noexcept
        {
            const auto at = std::clamp (meta.samplePosition, 0, std::max (0, std::max (blockSamples, offset + n) - 1)) - offset;
            return at >= 0 && at < n ? at : -1;
        };
        // 1. Transport requests
        if (pendingStopRelease.exchange (false))
        {
            loopXfade.remaining = 0;
            releaseHeldNotes (snap);
            chaseControllers (snap, 0.0, 0, true);   // stopped: bends and pedals back to rest for previews
        }

        if (const auto seek = pendingSeek.exchange (-1.0); seek >= 0.0)
        {
            loopXfade.remaining = 0;
            releaseHeldNotes (snap);
        }

        if (pendingPanic.exchange (false))
        {
            for (auto& slot : snap.instruments)
            {
                auto& rt = *slot.runtime;
                const int channels = rt.plugin != nullptr ? 16 : 1;
                for (int ch = 1; ch <= channels; ++ch)
                {
                    rt.midi.addEvent (juce::MidiMessage::controllerEvent (ch, 64, 0), 0);
                    rt.midi.addEvent (juce::MidiMessage::allSoundOff (ch), 0);
                    rt.midi.addEvent (juce::MidiMessage::allNotesOff (ch), 0);
                    rt.midi.addEvent (juce::MidiMessage::pitchWheel (ch, 8192), 0);
                }
                rt.held.reset();
            }
        }

        // 2. Previews and live input
        {
            const auto ready = previewFifo.getNumReady();
            if (ready > 0)
            {
                const auto scope = previewFifo.read (ready);
                auto handle = [&snap] (const PreviewEvent& e)
                {
                    if (auto* slot = snap.findInstrument (e.instrument))
                        slot->runtime->midi.addEvent (e.data, 3, 0);
                };
                for (int i = 0; i < scope.blockSize1; ++i) handle (previewEvents[static_cast<size_t> (scope.startIndex1 + i)]);
                for (int i = 0; i < scope.blockSize2; ++i) handle (previewEvents[static_cast<size_t> (scope.startIndex2 + i)]);
            }
        }

        if (liveMidi != nullptr && ! liveMidi->isEmpty())
        {
            if (auto* slot = snap.findInstrument (liveInstrument.load()))
                for (const auto meta : *liveMidi)
                    if (const auto at = liveAt (meta); at >= 0)
                        slot->runtime->midi.addEvent (meta.data, meta.numBytes, at);

            // The score log: every note-on and note-off, playing or not (ADR-0072).
            {
                const auto base = samplesDone.load (std::memory_order_relaxed);
                const auto instrument = liveInstrument.load();
                for (const auto meta : *liveMidi)
                {
                    const auto type = meta.numBytes == 3 ? (meta.data[0] & 0xf0) : 0;
                    const auto at = liveAt (meta);
                    if ((type != 0x90 && type != 0x80) || at < 0)
                        continue;
                    const auto scope = logFifo.write (1);
                    if (scope.blockSize1 + scope.blockSize2 != 1)
                        break;
                    auto& e = logged[static_cast<size_t> (scope.blockSize1 == 1 ? scope.startIndex1 : scope.startIndex2)];
                    e.sample = base + static_cast<std::uint64_t> (offset + at);
                    e.instrument = instrument;
                    e.data[0] = meta.data[0];
                    e.data[1] = meta.data[1];
                    e.data[2] = meta.data[2];
                }
            }

            // Step recording: keep note-ons, playing or not (dropped if the FIFO is full).
            if (tapping.load (std::memory_order_relaxed))
                for (const auto meta : *liveMidi)
                    if (meta.numBytes == 3 && (meta.data[0] & 0xf0) == 0x90 && meta.data[2] > 0 && liveAt (meta) >= 0)
                    {
                        const auto scope = tapFifo.write (1);
                        if (scope.blockSize1 + scope.blockSize2 != 1)
                            break;
                        auto& t = tapped[static_cast<size_t> (scope.blockSize1 == 1 ? scope.startIndex1 : scope.startIndex2)];
                        t.key = meta.data[1];
                        t.velocity = meta.data[2];
                    }

            // Recording: keep channel messages with their song position (dropped if the FIFO is full).
            if (capturing.load (std::memory_order_relaxed) && playing.load())
            {
                const auto beatsPerSample = snap.tempoAt (playhead.load()) / 60.0 / sampleRate;
                for (const auto meta : *liveMidi)
                {
                    const auto at = liveAt (meta);
                    if (meta.numBytes < 2 || meta.numBytes > 3 || (meta.data[0] & 0xf0) < 0x80 || (meta.data[0] & 0xf0) == 0xf0 || at < 0)
                        continue;
                    const auto scope = captureFifo.write (1);
                    if (scope.blockSize1 + scope.blockSize2 != 1)
                        break;
                    auto& e = captured[static_cast<size_t> (scope.blockSize1 == 1 ? scope.startIndex1 : scope.startIndex2)];
                    // During a count-in the playhead waits, so the true position is earlier.
                    e.beat = playhead.load() - countIn.load() + at * beatsPerSample;
                    e.data[0] = meta.data[0];
                    e.data[1] = meta.data[1];
                    e.data[2] = meta.numBytes == 3 ? meta.data[2] : 0;
                    e.pass = loopWraps.load (std::memory_order_relaxed);
                }
            }
        }

        // 3. Clear the buses, then add the monitored input (before the channel's effects)
        for (int c = 0; c < numChannels; ++c)
            if (snap.channels[static_cast<size_t> (c)].active)
                buses[static_cast<size_t> (c)].clear (0, n);

        if (blockNumInputs > 0 && blockInputs[0] != nullptr)
        {
            // The looper's input meter, and Hear Input (the input to the master).
            const auto* inL = blockInputs[0] + offset;
            const auto* inR = blockNumInputs > 1 && blockInputs[1] != nullptr ? blockInputs[1] + offset : inL;
            float peak = 0.0f;
            for (int i = 0; i < n; ++i)
                peak = std::max ({ peak, std::abs (inL[i]), std::abs (inR[i]) });
            if (peak > inputLevel.load (std::memory_order_relaxed))
                inputLevel.store (peak, std::memory_order_relaxed);
            const bool masterMonitors = std::any_of (snap.monitorChannels.begin(), snap.monitorChannels.end(),
                                                     [] (const auto& f) { return f.channel == 0; });
            if (snap.hearInput && ! masterMonitors && snap.channels[0].active)
            {
                buses[0].addFrom (0, 0, inL, n);
                buses[0].addFrom (1, 0, inR, n);
            }
        }

        if (blockNumInputs > 0 && ! snap.monitorChannels.empty())
        {
            for (const auto& f : snap.monitorChannels)
            {
                if (f.first >= blockNumInputs || ! snap.channels[static_cast<size_t> (f.channel)].active)
                    continue;   // the device does not have this input
                const auto* inL = blockInputs[f.first];
                const auto* inR = f.count > 1 && f.first + 1 < blockNumInputs && blockInputs[f.first + 1] != nullptr
                                    ? blockInputs[f.first + 1] : inL;
                if (inL == nullptr)
                    continue;
                auto& bus = buses[static_cast<size_t> (f.channel)];
                bus.addFrom (0, 0, inL + offset, n);
                bus.addFrom (1, 0, inR + offset, n);
            }
        }

        // 4. Automation at this chunk's song position (stopped too, so what you hear
        //    matches the curve under the playhead). Fader gains ramp across the chunk.
        std::array<float, numChannels> autoVolume {}, autoPan {};
        std::array<bool, numChannels> hasVolume {}, hasPan {};
        if (! snap.automation.empty())
        {
            const auto beat = playhead.load();
            for (auto& a : snap.automation)
            {
                const auto c = static_cast<size_t> (a.lane.channel);
                if (isAutomationOverridden (a.lane.id))
                {
                    if (a.lane.target == model::AutomationTarget::sendLevel
                        && c < static_cast<size_t> (numChannels) && a.sendIndex >= 0
                        && static_cast<size_t> (a.sendIndex) < snap.channels[c].sends.size())
                    {
                        auto& sd = snap.channels[c].sends[static_cast<size_t> (a.sendIndex)];
                        sd.level = sd.baseLevel;
                        sd.drivenByAutomation = false;
                    }
                    continue;
                }
                const auto v = a.lane.valueAt (beat);
                switch (a.lane.target)
                {
                    case model::AutomationTarget::volume: autoVolume[c] = std::clamp (v, 0.0f, 2.0f); hasVolume[c] = true; break;
                    case model::AutomationTarget::pan:    autoPan[c] = std::clamp (v, -1.0f, 1.0f); hasPan[c] = true; break;
                    case model::AutomationTarget::sendLevel:
                        if (c < static_cast<size_t> (numChannels) && a.sendIndex >= 0
                            && static_cast<size_t> (a.sendIndex) < snap.channels[c].sends.size())
                        {
                            auto& sd = snap.channels[c].sends[static_cast<size_t> (a.sendIndex)];
                            sd.level = std::clamp (v, 0.0f, model::Send::maxLevel) * sd.sign;
                            sd.drivenByAutomation = true;
                        }
                        break;
                    case model::AutomationTarget::effectParam:
                        if (a.effect->builtIn != nullptr)
                            a.effect->builtIn->setParam (a.paramIndex, v);
                        else if (a.effect->plugin != nullptr && std::abs (v - a.lastSent) > 1.0e-5f)
                        {
                            a.effect->plugin->setParameter (a.paramIndex, std::clamp (v, 0.0f, 1.0f));
                            a.lastSent = v;
                        }
                        break;
                }
            }
            for (size_t c = 0; c < static_cast<size_t> (numChannels); ++c)
                if (hasVolume[c] || hasPan[c])
                {
                    auto& state = snap.channels[c];
                    state.gain = panGains (c == 0 ? model::PanLaw::linear0dB : snap.panLaw,
                                           (hasVolume[c] ? autoVolume[c] : state.volume) * state.vcaGain,
                                           hasPan[c] ? autoPan[c] : state.pan);
                }
            // A channel whose volume or pan lane is overridden (being written) goes back to its
            // fader, instead of staying where the curve last put it (audit L5).
            for (const auto& a : snap.automation)
                if (const auto c = static_cast<size_t> (a.lane.channel);
                    c < static_cast<size_t> (numChannels) && ! hasVolume[c] && ! hasPan[c]
                    && (a.lane.target == model::AutomationTarget::volume || a.lane.target == model::AutomationTarget::pan))
                {
                    auto& state = snap.channels[c];
                    state.gain = panGains (c == 0 ? model::PanLaw::linear0dB : snap.panLaw, state.volume * state.vcaGain, state.pan);
                }
        }

        // Where the song is at the start of this chunk, for plugins that follow the host (audit H2).
        // Taken before the position advances below; the chunk holds one tempo.
        {
            auto& t = blockTransport;
            const bool isPlaying = playing.load();
            const auto at = playhead.load() - (isPlaying ? countIn.load() : 0.0);
            t.playing = isPlaying;
            t.recording = isPlaying && capturing.load (std::memory_order_relaxed);
            t.looping = snap.loop;
            t.bpm = snap.tempoAt (std::max (0.0, at));
            activeBpm.store (t.bpm, std::memory_order_relaxed);
            t.beat = at;
            t.seconds = at >= 0.0 ? snap.secondsAt (at) : at * 60.0 / t.bpm;
            t.samples = static_cast<std::int64_t> (std::llround (t.seconds * sampleRate));
            t.timeSigNumerator = snap.timeSigNumerator;
            t.timeSigDenominator = snap.timeSigDenominator;
            const auto bar = snap.beatsPerBar > 0.0 ? std::floor (at / snap.beatsPerBar) : 0.0;
            t.barNumber = static_cast<int> (bar);
            t.barStartBeat = bar * snap.beatsPerBar;
            t.loopStartBeat = snap.loopStart;
            t.loopEndBeat = snap.loopEnd;
            t.loopStartSeconds = snap.secondsAt (snap.loopStart);
            t.loopEndSeconds = snap.secondsAt (snap.loopEnd);
        }

        // 5. Song position: count-in clicks, then schedule notes, play audio clips, click
        if (playing.load())
        {
            auto from = playhead.load();
            // The process loop cuts chunks at tempo changes, so one tempo holds for the chunk.
            const auto beatsPerSample = snap.tempoAt (from) / 60.0 / sampleRate;
            int start = 0;   // first sample of the song in this chunk (after a count-in)

            if (const auto left = countIn.load(); left > 0.0)
            {
                const auto countInSamples = std::clamp (static_cast<int> (std::ceil (left / beatsPerSample - 1.0e-9)), 0, n);
                const auto clickFrom = from - left;
                renderMetronome (clickFrom, clickFrom + countInSamples * beatsPerSample, 0, beatsPerSample, snap.beatsPerBar, true);
                countIn.store (countInSamples < n ? 0.0 : std::max (0.0, left - n * beatsPerSample));
                start = countInSamples < n ? countInSamples : n;
            }

            const auto songSamples = n - start;
            const auto to = from + songSamples * beatsPerSample;
            const auto songFrom = from;

            if (songSamples > 0 && chasePending.exchange (false))
                chaseControllers (snap, from, start);

            auto renderAudioClipsLoop = [&] (double segBeat, int segOff, int segN, double segBps)
            {
                if (segN <= 0)
                    return;
                if (loopXfade.remaining <= 0 || loopXfade.total <= 0)
                {
                    renderAudioClips (snap, segBeat, segOff, segN, segBps, { 0, 0, false });
                    return;
                }
                const auto done = loopXfade.total - loopXfade.remaining;
                const auto xfN = std::min (segN, loopXfade.remaining);
                renderAudioClips (snap, segBeat, segOff, segN, segBps, { done, loopXfade.total, false });
                renderAudioClips (snap, loopXfade.tailBeat, segOff, xfN, loopXfade.tailBps, { done, loopXfade.total, true });
                loopXfade.tailBeat += xfN * loopXfade.tailBps;
                loopXfade.remaining -= xfN;
            };

            if (songSamples <= 0)
            {
                // Still counting in: the playhead waits.
                recordTranslateSpan (offset, n, snap.secondsAt (from), false);
            }
            else if (snap.loop && from < snap.loopEnd && to >= snap.loopEnd - 1.0e-9)
            {
                if (start > 0)
                    recordTranslateSpan (offset, start, snap.secondsAt (from), false);
                const auto firstSamples = std::clamp (static_cast<int> (std::ceil ((snap.loopEnd - from) / beatsPerSample - 1.0e-9)), 0, songSamples);
                recordTranslateSpan (offset + start, firstSamples, snap.secondsAt (from), true);
                scheduleSegment (snap, from, snap.loopEnd, start, beatsPerSample);
                renderAudioClipsLoop (from, start, firstSamples, beatsPerSample);
                renderMetronome (from, snap.loopEnd, start, beatsPerSample, snap.beatsPerBar);

                // Notes still sounding at the loop end stop exactly there.
                for (auto& slot : snap.instruments)
                {
                    auto& rt = *slot.runtime;
                    if (rt.held.any())
                        rt.held.releaseAll (rt.midi, std::min (start + firstSamples, n - 1));
                }

                loopWraps.fetch_add (1, std::memory_order_relaxed);
                chaseControllers (snap, snap.loopStart, std::min (start + firstSamples, n - 1));
                // Short equal-sum crossfade across the loop wrap so continuous audio stems don't click (ADR-0126).
                const auto xfadeLen = std::clamp (static_cast<int> (std::lround (0.003 * sampleRate)), 16, 256);
                loopXfade = { xfadeLen, xfadeLen, snap.loopEnd, beatsPerSample };
                // After the wrap the song runs at the loop start's tempo, not the loop end's (audit M2).
                const auto rest = songSamples - firstSamples;
                const auto wrapBeatsPerSample = snap.tempoAt (snap.loopStart) / 60.0 / sampleRate;
                const auto restEnd = snap.loopStart + rest * wrapBeatsPerSample;
                if (rest > 0)
                {
                    recordTranslateSpan (offset + start + firstSamples, rest, snap.secondsAt (snap.loopStart), true);
                    scheduleSegment (snap, snap.loopStart, restEnd, start + firstSamples, wrapBeatsPerSample);
                    renderAudioClipsLoop (snap.loopStart, start + firstSamples, rest, wrapBeatsPerSample);
                    renderMetronome (snap.loopStart, restEnd, start + firstSamples, wrapBeatsPerSample, snap.beatsPerBar);
                }
                from = restEnd;
            }
            else
            {
                if (start > 0)
                    recordTranslateSpan (offset, start, snap.secondsAt (from), false);
                recordTranslateSpan (offset + start, songSamples, snap.secondsAt (from), true);
                scheduleSegment (snap, from, to, start, beatsPerSample);
                renderAudioClipsLoop (from, start, songSamples, beatsPerSample);
                renderMetronome (from, to, start, beatsPerSample, snap.beatsPerBar);
                from = to;
            }

            if (songSamples > 0)
                renderLooper (snap, songFrom, start, songSamples, beatsPerSample, offset);

            // A seek issued during this block wins over the advanced position.
            if (pendingSeek.load() < 0.0)
                playhead.store (from);
        }
        else
        {
            // Stopped: the looper clock restarts with the next play. A recording that was
            // capturing is dropped; one only finishing its latency tail is complete.
            recordTranslateSpan (offset, n, snap.secondsAt (playhead.load (std::memory_order_relaxed)), false);
            loopXfade.remaining = 0;
            looperRunning = false;
            if (auto* rec = loopRecording.load (std::memory_order_acquire))
            {
                if (rec->advance (LoopRecordPhase::recording, LoopRecordPhase::cancelled))
                    padStates[static_cast<size_t> (rec->pad)].store (static_cast<int> (PadState::stopped));
                else if (rec->state() == LoopRecordPhase::tail)
                {
                    rec->written.store (rec->total());
                    rec->advance (LoopRecordPhase::tail, LoopRecordPhase::done);
                }
            }
            for (auto& progress : padProgress)
                progress.store (0.0f, std::memory_order_relaxed);
        }

        // 6. Instruments into their mixer channels
        for (auto& slot : snap.instruments)
        {
            auto& rt = *slot.runtime;
            if (! rt.canRender() || rt.buffer.getNumSamples() < n)
                continue;

            if (slot.idle && rt.id != liveInstrument.load (std::memory_order_relaxed))
            {
                if (! rt.midi.isEmpty())
                    rt.awakeSamples = static_cast<int> (sampleRate * idleWakeSeconds);  // previews and their tails
                if (rt.awakeSamples <= 0)
                    continue;
                rt.awakeSamples -= n;
            }

            rt.buffer.clear (0, n);
            auto* left = rt.buffer.getWritePointer (0);
            auto* right = rt.buffer.getWritePointer (1);

            if (rt.drummer != nullptr)
            {
                // Pads with a channel of their own go straight there; the rest into this instrument's buffer.
                DrummerInstrument::Routes routes;
                for (size_t p = 0; p < routes.size(); ++p)
                {
                    const auto c = static_cast<int> (slot.padChannels[p]);
                    if (c < 0)
                        routes[p] = { left, right, 1.0f, 1.0f };
                    else if (! slot.muted && snap.channels[static_cast<size_t> (c)].active)
                    {
                        auto& bus = buses[static_cast<size_t> (c)];
                        routes[p] = { bus.getWritePointer (0), bus.getWritePointer (1), slot.gain.left, slot.gain.right };
                    }
                }
                rt.drummer->renderRouted (routes, n, rt.midi);
            }
            else if (rt.builtIn != nullptr)
                rt.builtIn->render (left, right, n, rt.midi);
            else
            {
                if (slot.midiChannel > 1 && ! rt.midi.isEmpty())
                {
                    // The plugin listens on another channel: move every channel message there. Note groups
                    // (ADR-0068) count up from the instrument's channel, wrapping after 16.
                    rt.channelScratch.clear();
                    for (const auto meta : rt.midi)
                    {
                        std::uint8_t bytes[3] {};
                        const auto size = std::min (meta.numBytes, 3);
                        std::copy (meta.data, meta.data + size, bytes);
                        if (bytes[0] >= 0x80 && bytes[0] < 0xf0)
                            bytes[0] = static_cast<std::uint8_t> ((bytes[0] & 0xf0) | (((bytes[0] & 0x0f) + slot.midiChannel - 1) % 16));
                        rt.channelScratch.addEvent (bytes, size, meta.samplePosition);
                    }
                    rt.midi.swapWith (rt.channelScratch);
                }
                rt.plugin->setTransport (blockTransport);
                rt.plugin->process (rt.buffer.getArrayOfWritePointers(), 2, n, rt.midi);
            }

            const auto& channel = snap.channels[static_cast<size_t> (slot.channel)];
            if (slot.muted || ! channel.active)
                continue;

            auto& bus = buses[static_cast<size_t> (slot.channel)];
            bus.addFrom (0, 0, left, n, slot.gain.left);
            bus.addFrom (1, 0, right, n, slot.gain.right);
        }

        // Align direct sources (clips, instruments, monitored input, looper) with slower incoming
        // buses, sends or sidechain keys before channels sum into each other (ADR-0126).
        for (int c = 0; c < numChannels; ++c)
        {
            const auto& state = snap.channels[static_cast<size_t> (c)];
            if (state.active && state.inputLine != nullptr && state.inputDelay > 0)
            {
                auto& bus = buses[static_cast<size_t> (c)];
                state.inputLine->process (bus.getWritePointer (0), bus.getWritePointer (1), n, state.inputDelay);
            }
        }

        // 7. Channels in mixing order (sources before the buses they feed), then the master.
        static const juce::MidiBuffer noMidi;
        const auto declickStep = 1.0f / std::max (1.0f, static_cast<float> (std::lround (0.005 * sampleRate)));
        auto processChannel = [&] (int c, float* destL, float* destR)
        {
            auto& state = snap.channels[static_cast<size_t> (c)];
            auto& bus = buses[static_cast<size_t> (c)];
            auto* l = bus.getWritePointer (0);
            auto* r = bus.getWritePointer (1);

            // Read-only pre-FX mono tap for Single-Cycle Scope before/after comparison (ADR-0162).
            if (c == spectrumChannel.load (std::memory_order_relaxed) && spectrumPreRing != nullptr)
            {
                auto& ring = *spectrumPreRing;
                auto at = spectrumPreWritten.load (std::memory_order_relaxed);
                for (int i = 0; i < n; ++i, ++at)
                    ring[static_cast<size_t> (at % spectrumCapacity)].store (0.5f * (l[i] + r[i]), std::memory_order_relaxed);
                spectrumPreWritten.store (at, std::memory_order_release);
            }

            for (const auto& slot : state.effects)
            {
                auto& fx = *slot.runtime;
                if (! fx.prepared)
                    continue;
                const float targetMix = slot.bypassed ? 0.0f : 1.0f;
                if (! fx.bypassPrimed)
                {
                    fx.bypassMix = targetMix;
                    fx.bypassPrimed = true;
                }
                if (slot.bypassed && fx.bypassMix <= 0.0f)
                    continue;

                const bool crossfading = (fx.bypassMix != targetMix) && bypassScratch.getNumSamples() >= n;
                if (crossfading)
                {
                    bypassScratch.copyFrom (0, 0, l, n);
                    bypassScratch.copyFrom (1, 0, r, n);
                }

                const float* keyL = nullptr;
                const float* keyR = nullptr;
                if (slot.sidechain > 0)
                {
                    const auto& keyTap = taps[static_cast<size_t> (slot.sidechain)];
                    if (slot.sidechainLine != nullptr && slot.sidechainDelay > 0 && sidechainScratch.getNumSamples() >= n)
                    {
                        sidechainScratch.copyFrom (0, 0, keyTap, 0, 0, n);
                        sidechainScratch.copyFrom (1, 0, keyTap, 1, 0, n);
                        slot.sidechainLine->process (sidechainScratch.getWritePointer (0),
                                                     sidechainScratch.getWritePointer (1), n, slot.sidechainDelay);
                        keyL = sidechainScratch.getReadPointer (0);
                        keyR = sidechainScratch.getReadPointer (1);
                    }
                    else
                    {
                        keyL = keyTap.getReadPointer (0);
                        keyR = keyTap.getReadPointer (1);
                    }
                }

                if (fx.builtIn != nullptr)
                {
                    fx.builtIn->insertTap().begin (l, r, n);   // for the editor's displays (ADR-0208)
                    fx.builtIn->setTransportBeat (blockTransport.beat, blockTransport.playing);
                    fx.builtIn->process (l, r, n, keyL, keyR, snap.tempoAt (playhead.load()));
                }
                else
                {
                    fx.plugin->setTransport (blockTransport);
                    if (slot.sidechain > 0)   // audit H6: plugin effects hear their key too
                        fx.plugin->setSidechain (keyL, keyR);
                    fx.plugin->process (bus.getArrayOfWritePointers(), 2, n, noMidi);
                }
                // Stop any NaN/Inf from one insert poisoning downstream inserts, sends or buses (audit C2).
                constexpr float fxCeiling = 15.8489f;
                for (int i = 0; i < n; ++i)
                {
                    if (! std::isfinite (l[i]))      { l[i] = 0.0f; blockFaulted = true; }
                    else if (l[i] > fxCeiling)       { l[i] = fxCeiling; blockFaulted = true; }
                    else if (l[i] < -fxCeiling)      { l[i] = -fxCeiling; blockFaulted = true; }
                    if (! std::isfinite (r[i]))      { r[i] = 0.0f; blockFaulted = true; }
                    else if (r[i] > fxCeiling)       { r[i] = fxCeiling; blockFaulted = true; }
                    else if (r[i] < -fxCeiling)      { r[i] = -fxCeiling; blockFaulted = true; }
                }

                if (crossfading)
                {
                    const auto* dryL = bypassScratch.getReadPointer (0);
                    const auto* dryR = bypassScratch.getReadPointer (1);
                    auto mix = fx.bypassMix;
                    for (int i = 0; i < n; ++i)
                    {
                        if (mix < targetMix)      mix = std::min (targetMix, mix + declickStep);
                        else if (mix > targetMix) mix = std::max (targetMix, mix - declickStep);
                        l[i] = dryL[i] + mix * (l[i] - dryL[i]);
                        r[i] = dryR[i] + mix * (r[i] - dryR[i]);
                    }
                    fx.bypassMix = mix;
                }
                if (fx.builtIn != nullptr)
                    fx.builtIn->insertTap().end (l, r, n);
            }

            // The channel's own controls (ADR-0069): EQ, then mono, polarity, separation, swap, track delay.
            auto& eq = channelEqs[static_cast<size_t> (c)];
            eq.set (state.eq);
            if (state.eqOn)
                eq.process (l, r, n);

            if (state.mono)
                for (int i = 0; i < n; ++i)
                    l[i] = r[i] = 0.5f * (l[i] + r[i]);

            dsp::applyStereoTools (l, r, n, state.invert, state.separation, state.swap);
            if (state.trackDelay != nullptr)
                state.trackDelay->process (l, r, n, static_cast<int> (std::lround (state.delayMs * 0.001 * sampleRate)));

            // A send's copy, smoothed per-sample for click-free automation (ADR-0181) and delayed
            // for compensation when needed (applied after send gain so automation stays sample-aligned with PDC).
            auto sendInto = [&] (const Snapshot::SendPlay& sd, const float* srcL, const float* srcR)
            {
                auto& target = buses[static_cast<size_t> (sd.target)];
                const size_t key = static_cast<size_t> (c) * static_cast<size_t> (numChannels) + static_cast<size_t> (sd.target);
                float targetGain = sd.level;
                if (! sd.drivenByAutomation && liveSendGain != nullptr && key < liveSendGain->size())
                {
                    const float live = (*liveSendGain)[key].load (std::memory_order_relaxed);
                    if (live >= 0.0f)
                        targetGain = live * sd.sign;
                }
                float g = targetGain;
                if (key < smoothedSendLevel.size() && key < sendGainPrimed.size())
                {
                    if (sendGainPrimed[key] == 0)
                    {
                        smoothedSendLevel[key] = targetGain;
                        sendGainPrimed[key] = 1;
                    }
                    g = smoothedSendLevel[key];
                }
                const bool delayed = sd.line != nullptr && sd.delay > 0 && sendScratch.getNumSamples() >= n;
                if (std::abs (targetGain - g) <= 1.0e-7f)
                {
                    if (key < smoothedSendLevel.size())
                        smoothedSendLevel[key] = targetGain;
                    if (! delayed)
                    {
                        if (targetGain != 0.0f)
                        {
                            target.addFrom (0, 0, srcL, n, targetGain);
                            target.addFrom (1, 0, srcR, n, targetGain);
                        }
                        return;
                    }
                    auto* sL = sendScratch.getWritePointer (0);
                    auto* sR = sendScratch.getWritePointer (1);
                    if (targetGain != 0.0f)
                    {
                        juce::FloatVectorOperations::copyWithMultiply (sL, srcL, targetGain, n);
                        juce::FloatVectorOperations::copyWithMultiply (sR, srcR, targetGain, n);
                    }
                    else
                    {
                        juce::FloatVectorOperations::clear (sL, n);
                        juce::FloatVectorOperations::clear (sR, n);
                    }
                    sd.line->process (sL, sR, n, sd.delay);
                    target.addFrom (0, 0, sL, n);
                    target.addFrom (1, 0, sR, n);
                    return;
                }
                const float step = (targetGain - g) / static_cast<float> (n);
                if (! delayed)
                {
                    auto* dstL = target.getWritePointer (0);
                    auto* dstR = target.getWritePointer (1);
                    for (int i = 0; i < n; ++i)
                    {
                        g += step;
                        dstL[i] += srcL[i] * g;
                        dstR[i] += srcR[i] * g;
                    }
                }
                else
                {
                    auto* sL = sendScratch.getWritePointer (0);
                    auto* sR = sendScratch.getWritePointer (1);
                    for (int i = 0; i < n; ++i)
                    {
                        g += step;
                        sL[i] = srcL[i] * g;
                        sR[i] = srcR[i] * g;
                    }
                    sd.line->process (sL, sR, n, sd.delay);
                    target.addFrom (0, 0, sL, n);
                    target.addFrom (1, 0, sR, n);
                }
                if (key < smoothedSendLevel.size())
                    smoothedSendLevel[key] = targetGain;
            };

            if (state.needsTap)
            {
                auto& tap = taps[static_cast<size_t> (c)];
                tap.copyFrom (0, 0, l, n);
                tap.copyFrom (1, 0, r, n);
            }

            const auto targetL = state.audible ? state.gain.left : 0.0f;
            const auto targetR = state.audible ? state.gain.right : 0.0f;
            const auto targetPre = state.audible ? 1.0f : 0.0f;
            auto& gl = smoothedL[static_cast<size_t> (c)];
            auto& gr = smoothedR[static_cast<size_t> (c)];
            auto& pre = smoothedPreFader[static_cast<size_t> (c)];
            if (! gainPrimed[static_cast<size_t> (c)])
            {
                gl = targetL;   // no fade-in from silence on the first block
                gr = targetR;
                pre = targetPre;
                gainPrimed[static_cast<size_t> (c)] = true;
            }

            // Pre-fader sends (ramped click-free when the channel is muted or soloed out, ADR-0126).
            if (pre > 0.0f || targetPre > 0.0f)
            {
                const float* preL = l;
                const float* preR = r;
                if ((pre != targetPre || pre < 1.0f) && bypassScratch.getNumSamples() >= n)
                {
                    auto* dstL = bypassScratch.getWritePointer (0);
                    auto* dstR = bypassScratch.getWritePointer (1);
                    auto g = pre;
                    for (int i = 0; i < n; ++i)
                    {
                        if (g < targetPre)      g = std::min (targetPre, g + declickStep);
                        else if (g > targetPre) g = std::max (targetPre, g - declickStep);
                        dstL[i] = l[i] * g;
                        dstR[i] = r[i] * g;
                    }
                    pre = g;
                    preL = dstL;
                    preR = dstR;
                }
                else
                {
                    pre = targetPre;
                }
                for (const auto& sd : state.sends)
                    if (sd.preFader)
                        sendInto (sd, preL, preR);
            }
            const auto stepL = (targetL - gl) / static_cast<float> (n);
            const auto stepR = (targetR - gr) / static_cast<float> (n);

            float peakL = 0.0f, peakR = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                gl += stepL;
                gr += stepR;
                l[i] *= gl;
                r[i] *= gr;
                peakL = std::max (peakL, std::fabs (l[i]));
                peakR = std::max (peakR, std::fabs (r[i]));
            }
            gl = targetL;
            gr = targetR;

            storeMax (peaks[static_cast<size_t> (c)].left, peakL);
            storeMax (peaks[static_cast<size_t> (c)].right, peakR);
            {
                const float decay = std::pow (0.5f, static_cast<float> (n) / static_cast<float> (std::max (1.0, sampleRate) * 0.06));
                auto& lp = livePeaks[static_cast<size_t> (c)];
                const float nextL = std::max (peakL, lp.left.load (std::memory_order_relaxed) * decay);
                const float nextR = std::max (peakR, lp.right.load (std::memory_order_relaxed) * decay);
                lp.left.store (nextL < 1.0e-6f ? 0.0f : nextL, std::memory_order_relaxed);
                lp.right.store (nextR < 1.0e-6f ? 0.0f : nextR, std::memory_order_relaxed);
                processedChannelThisChunk[static_cast<size_t> (c)] = true;
            }
            if (c == spectrumChannel.load (std::memory_order_relaxed))
            {
                auto at = spectrumWritten.load (std::memory_order_relaxed);
                for (int i = 0; i < n; ++i, ++at)
                    spectrumRing[static_cast<size_t> (at % spectrumCapacity)].store (0.5f * (l[i] + r[i]), std::memory_order_relaxed);
                spectrumWritten.store (at, std::memory_order_release);
            }

            for (const auto& sd : state.sends)
                if (! sd.preFader)
                    sendInto (sd, l, r);

            if (state.outputLine != nullptr)
                state.outputLine->process (l, r, n, state.outputDelay);

            if (destL != nullptr) juce::FloatVectorOperations::add (destL, l, n);
            if (destR != nullptr) juce::FloatVectorOperations::add (destR, r, n);
        };

        processedChannelThisChunk.fill (false);
        for (const auto c : snap.order)
        {
            const auto& state = snap.channels[static_cast<size_t> (c)];
            if (! state.active)
                continue;
            if (state.directOut < 0)
            {
                processChannel (c, nullptr, nullptr);   // nowhere: meters and sends still run
                continue;
            }
            if (state.directOut > 0)
            {
                // Straight to a device output pair, past the master (and out of renders, which
                // only take the master). A pair the device does not have stays silent.
                const auto left = (state.directOut - 1) * 2, right = left + 1;
                float* hwL = left < numOutputs && outputs[left] != nullptr ? outputs[left] + offset : nullptr;
                float* hwR = right < numOutputs && outputs[right] != nullptr ? outputs[right] + offset : nullptr;
                processChannel (c, hwL, hwR);
                continue;
            }
            auto& dest = buses[static_cast<size_t> (state.output)];
            processChannel (c, dest.getWritePointer (0), dest.getWritePointer (1));
        }

        auto& master = buses[0];
        const bool logBefore = audioLogBefore.load (std::memory_order_relaxed);
        if (logBefore)
            audioLogBuffer.write (master.getReadPointer (0), master.getReadPointer (1), n);
        float* outL = outputs[0] != nullptr ? outputs[0] + offset : nullptr;
        float* outR = numOutputs > 1 && outputs[1] != nullptr ? outputs[1] + offset : nullptr;

        if (outR == nullptr && outL != nullptr)
        {
            // Mono device: fold the master down.
            processChannel (0, nullptr, nullptr);
            juce::FloatVectorOperations::addWithMultiply (outL, master.getReadPointer (0), 0.5f, n);
            juce::FloatVectorOperations::addWithMultiply (outL, master.getReadPointer (1), 0.5f, n);
        }
        else
        {
            processChannel (0, outL, outR);
        }

        loudness.process (master.getReadPointer (0), master.getReadPointer (1), n);
        if (! logBefore)
            audioLogBuffer.write (master.getReadPointer (0), master.getReadPointer (1), n);

        // Decay non-destructive peak readings on channels that did not process this chunk.
        const float inactiveDecay = std::pow (0.5f, static_cast<float> (n) / static_cast<float> (std::max (1.0, sampleRate) * 0.06));
        for (size_t c = 0; c < static_cast<size_t> (numChannels); ++c)
            if (! processedChannelThisChunk[c])
            {
                auto& lp = livePeaks[c];
                const float lVal = lp.left.load (std::memory_order_relaxed);
                const float rVal = lp.right.load (std::memory_order_relaxed);
                if (lVal > 0.0f)
                {
                    const float next = lVal * inactiveDecay;
                    lp.left.store (next < 1.0e-6f ? 0.0f : next, std::memory_order_relaxed);
                }
                if (rVal > 0.0f)
                {
                    const float next = rVal * inactiveDecay;
                    lp.right.store (next < 1.0e-6f ? 0.0f : next, std::memory_order_relaxed);
                }
            }
    }

    void ProjectPlayer::scheduleSegment (Snapshot& snap, double fromBeat, double toBeat, int sampleOffset, double beatsPerSample) noexcept
    {
        auto it = std::lower_bound (snap.events.begin(), snap.events.end(), fromBeat,
                                    [] (const Snapshot::Event& e, double beat) { return e.beat < beat; });
        const auto limit = blockSize - 1;

        for (; it != snap.events.end() && it->beat < toBeat; ++it)
        {
            auto& rt = *it->instrument;
            const auto pos = std::clamp (sampleOffset + static_cast<int> ((it->beat - fromBeat) / beatsPerSample), 0, limit);
            if (it->status == 0xf0)
            {
                std::uint8_t message[expression::messageBytes];
                expression::encode (message, static_cast<expression::Type> (it->velocity), it->key, it->aux, it->value);
                rt.midi.addEvent (message, expression::messageBytes, pos);
                continue;
            }
            // Note groups (ADR-0068) go out on their MIDI channel (plugins only; the player sets channel 0 for others).
            // Articulation switches (ADR-0106) may set a channel on controllers and programs too; others leave it 0.
            const std::uint8_t data[3] { static_cast<std::uint8_t> (it->status | (it->channel & 0x0f)),
                                         it->key, it->velocity };

            if (it->status == 0xb0 || it->status == 0xe0)
            {
                rt.midi.addEvent (data, 3, pos);
                continue;
            }
            if (it->status == 0xc0)
            {
                rt.midi.addEvent (data, 2, pos);
                continue;
            }
            auto& held = rt.held.byChannel[static_cast<size_t> (it->channel & 0x0f)];
            if (it->status == 0x90)
            {
                if (held.test (it->key))  // retrigger: end the old note first
                    rt.midi.addEvent (juce::MidiMessage::noteOff (1 + (it->channel & 0x0f), it->key), pos);
                held.set (it->key);
            }
            else
            {
                if (! held.test (it->key))
                    continue;  // its note-on was before the start position
                held.reset (it->key);
            }
            rt.midi.addEvent (data, 3, pos);
        }
    }

    // Looper, audio thread

    void ProjectPlayer::pushLooperEvent (int pad, bool started, double beat, double anchor) noexcept
    {
        const auto scope = looperEventFifo.write (1);
        if (scope.blockSize1 + scope.blockSize2 != 1)
            return;
        looperEvents[static_cast<size_t> (scope.blockSize1 == 1 ? scope.startIndex1 : scope.startIndex2)] = { pad, started, beat, anchor };
    }

    void ProjectPlayer::stopPad (size_t pad, double beat) noexcept
    {
        const auto was = static_cast<PadState> (padStates[pad].exchange (static_cast<int> (PadState::stopped)));
        if (was == PadState::playing || was == PadState::queuedStop)
            pushLooperEvent (static_cast<int> (pad), false, beat, 0.0);
    }

    void ProjectPlayer::startPad (Snapshot& snap, size_t pad, double anchor, double beat) noexcept
    {
        // A group lets one member play at a time.
        if (const auto group = snap.pads[pad].group; group > 0)
            for (size_t j = 0; j < snap.pads.size(); ++j)
                if (j != pad && snap.pads[j].group == group)
                    stopPad (j, beat);

        padAnchor[pad] = anchor;
        padStates[pad].store (static_cast<int> (PadState::playing));
        pushLooperEvent (static_cast<int> (pad), true, beat, anchor);
    }

    void ProjectPlayer::applyLaunches (Snapshot& snap, double beat) noexcept
    {
        lastLaunchBeat = beat;
        for (size_t i = 0; i < padStates.size(); ++i)
            if (static_cast<PadState> (padStates[i].load()) == PadState::queuedStop)
                stopPad (i, beat);
        for (size_t i = 0; i < padStates.size(); ++i)
        {
            auto expected = static_cast<int> (PadState::queuedPlay);
            if (padStates[i].compare_exchange_strong (expected, static_cast<int> (PadState::playing)))
                startPad (snap, i, beat, beat);
        }
    }

    void ProjectPlayer::renderLooper (Snapshot& snap, double songBeat, int sampleOffset, int numSamples,
                                      double beatsPerSample, int inputOffset) noexcept
    {
        if (! looperRunning || looperRestart.exchange (false))
        {
            looperBeat = songBeat;   // the clock starts on the song's bar grid
            looperRunning = true;
            lastLaunchBeat = -1.0e300;
            lastLooperBpm = snap.bpm;
        }

        auto* rec = loopRecording.load (std::memory_order_acquire);
        if (rec != nullptr && ! validPad (rec->pad))
            rec = nullptr;
        auto isPlaying = [this] (size_t i)
        {
            const auto st = static_cast<PadState> (padStates[i].load (std::memory_order_relaxed));
            return st == PadState::playing || st == PadState::queuedStop;
        };
        auto padLength = [&snap, rec] (size_t i)
        {
            if (rec != nullptr && static_cast<size_t> (rec->pad) == i
                && (rec->state() == LoopRecordPhase::tail || rec->state() == LoopRecordPhase::done))
                return rec->lengthBeats.load();
            return snap.pads[i].lengthBeats;
        };

        // A free first loop has just set the tempo: the pads keep their place in time.
        if (snap.bpm != lastLooperBpm)   // NOLINT: exact compare on purpose
        {
            if (keepTimeOnTempo.exchange (false) && lastLooperBpm > 0.0)
            {
                const auto ratio = snap.bpm / lastLooperBpm;
                for (size_t i = 0; i < padStates.size(); ++i)
                    if (isPlaying (i))
                    {
                        padAnchor[i] = looperBeat - (looperBeat - padAnchor[i]) * ratio;
                        pushLooperEvent (static_cast<int> (i), false, looperBeat, 0.0);
                        pushLooperEvent (static_cast<int> (i), true, padAnchor[i], padAnchor[i]);
                    }
                if (rec != nullptr && (rec->state() == LoopRecordPhase::tail || rec->state() == LoopRecordPhase::done))
                    rec->lengthBeats.store (rec->lengthBeats.load() * ratio);
                lastLaunchBeat = -1.0e300;
            }
            lastLooperBpm = snap.bpm;
        }

        const auto b0 = looperBeat;
        const auto b1 = b0 + numSamples * beatsPerSample;
        auto atOrAfter = [] (double from, double grid, double origin)
        {
            auto b = origin + std::ceil ((from - origin) / grid) * grid;
            while (b < from)
                b += grid;
            return b;
        };

        // The launch grid: bars, beats, or the starts of the longest playing loop.
        auto quantum = snap.launchQuantum;
        auto origin = 0.0;
        if (snap.launchOnLoop)
        {
            double longest = 0.0;
            for (size_t i = 0; i < padStates.size(); ++i)
                if (isPlaying (i) && ! snap.pads[i].oneShot && padLength (i) > longest)
                {
                    longest = padLength (i);
                    origin = padAnchor[i];
                }
            if (longest <= 0.0)
            {
                longest = snap.beatsPerBar;
                origin = 0.0;
            }
            quantum = longest;
        }

        // A tap that lands just after a launch point still counts for it: the pad starts
        // in phase, a few milliseconds into its loop.
        if (quantum > 0.0 && b0 > lastLaunchBeat && b0 - lastLaunchBeat <= lateTapGraceSeconds * snap.bpm / 60.0)
        {
            for (size_t i = 0; i < padStates.size(); ++i)
                if (static_cast<PadState> (padStates[i].load()) == PadState::queuedStop)
                    stopPad (i, b0);
            for (size_t i = 0; i < padStates.size(); ++i)
            {
                auto expected = static_cast<int> (PadState::queuedPlay);
                if (padStates[i].compare_exchange_strong (expected, static_cast<int> (PadState::playing)))
                    startPad (snap, i, lastLaunchBeat, b0);
            }
        }

        // An open recording gets its length when it is closed (or full).
        if (rec != nullptr && rec->open && rec->lengthSamples == 0 && rec->state() == LoopRecordPhase::recording)
        {
            double end = -1.0;
            if (rec->closeRequested.load())
            {
                end = rec->atOnce ? b0 : atOrAfter (b0, snap.beatsPerBar, 0.0);
                if (! rec->atOnce && end <= rec->startBeat + 1.0e-9)
                    end += snap.beatsPerBar;
                if (end <= rec->startBeat + 1.0e-9)
                    end = -1.0;
            }
            if (end < 0.0 && b1 - rec->startBeat >= rec->capacityBeats)
                end = rec->startBeat + rec->capacityBeats;
            if (end > 0.0)
            {
                rec->lengthBeats = end - rec->startBeat;
                rec->lengthSamples = std::clamp (static_cast<int> (std::llround (rec->lengthBeats * 60.0 / rec->bpm * rec->rate)),
                                                 2, rec->capacity);
            }
        }

        // Points in this chunk where something happens, in order: launch points, where an
        // armed recording starts, a recording's end and one-shots' ends.
        std::array<double, 5 + numPads> points {};
        int count = 0;
        auto add = [&] (double b) { if (b >= b0 && b < b1 && count < static_cast<int> (points.size())) points[static_cast<size_t> (count++)] = b; };
        if (quantum > 0.0)
            add (atOrAfter (b0, quantum, origin));
        else
            add (b0);

        double startAt = -1.0;   // where an armed recording starts, when it is in this chunk
        if (rec != nullptr)
        {
            const auto phase = rec->state();
            if (phase == LoopRecordPhase::armed)
            {
                if (rec->notBefore < 0.0)
                    rec->notBefore = b0 + rec->countInBeats;
                const auto earliest = std::max (b0, rec->notBefore);
                if (! rec->overdub)
                    startAt = rec->atOnce ? earliest : atOrAfter (earliest, snap.beatsPerBar, 0.0);
                else
                {
                    const auto pad = static_cast<size_t> (rec->pad);
                    if (isPlaying (pad) && rec->lengthBeats > 0.0)
                        startAt = atOrAfter (earliest, rec->lengthBeats, padAnchor[pad]);
                }
                if (startAt >= b1)
                    startAt = -1.0;
                if (startAt >= 0.0)
                    add (startAt);
            }
            else if (phase == LoopRecordPhase::recording && rec->lengthBeats > 0.0)
                add (rec->startBeat + rec->lengthBeats);
        }
        for (size_t i = 0; i < padStates.size(); ++i)
            if (snap.pads[i].oneShot && isPlaying (i))
                add (padAnchor[i] + padLength (i));
        std::sort (points.begin(), points.begin() + count);

        int done = 0;
        int recordFrom = rec != nullptr && (rec->state() == LoopRecordPhase::recording || rec->state() == LoopRecordPhase::tail) ? 0 : -1;
        for (int p = 0; p < count; ++p)
        {
            const auto beat = points[static_cast<size_t> (p)];
            const auto at = std::clamp (static_cast<int> (std::ceil ((beat - b0) / beatsPerSample)), done, numSamples);
            renderPads (snap, b0 + done * beatsPerSample, sampleOffset + done, at - done, beatsPerSample);
            done = at;

            // One-shots stop after one pass.
            for (size_t i = 0; i < padStates.size(); ++i)
                if (snap.pads[i].oneShot && isPlaying (i) && std::abs (beat - (padAnchor[i] + padLength (i))) < 1.0e-9)
                    stopPad (i, beat);

            const bool onLaunch = quantum <= 0.0 ? p == 0 && beat == b0   // NOLINT: exact
                                                 : std::abs (std::remainder (beat - origin, quantum)) < 1.0e-9;
            if (onLaunch)
                applyLaunches (snap, beat);

            if (rec == nullptr)
                continue;
            const auto pad = static_cast<size_t> (rec->pad);
            const auto phase = rec->state();
            if (phase == LoopRecordPhase::armed)
            {
                if (startAt >= 0.0 && std::abs (beat - startAt) < 1.0e-9
                    && (! rec->overdub || isPlaying (pad))
                    && rec->advance (LoopRecordPhase::armed, LoopRecordPhase::recording))
                {
                    rec->startBeat = beat;
                    recordFrom = at;
                    if (! rec->overdub)
                        stopPad (pad, beat);
                }
            }
            else if (phase == LoopRecordPhase::recording && rec->lengthBeats > 0.0
                     && std::abs (beat - (rec->startBeat + rec->lengthBeats)) < 1.0e-9)
            {
                // The loop is complete: the pad plays it from here, while the latency tail fills.
                if (rec->overdub)
                {
                    padAnchor[pad] = rec->startBeat;
                    padStates[pad].store (static_cast<int> (PadState::playing));
                }
                else
                    startPad (snap, pad, rec->startBeat, rec->startBeat);   // it sounded from its first pass
                rec->advance (LoopRecordPhase::recording, LoopRecordPhase::tail);
            }
        }
        renderPads (snap, b0 + done * beatsPerSample, sampleOffset + done, numSamples - done, beatsPerSample);

        // Capture the input (both the loop and its latency tail).
        if (rec != nullptr && recordFrom >= 0)
        {
            const auto phase = rec->state();
            if (phase == LoopRecordPhase::recording || phase == LoopRecordPhase::tail)
            {
                const auto written = rec->written.load (std::memory_order_relaxed);
                const auto todo = std::min (numSamples - recordFrom, rec->total() - written);
                if (todo > 0 && blockNumInputs > 0 && blockInputs[0] != nullptr)
                {
                    const auto* inL = blockInputs[0] + inputOffset + sampleOffset + recordFrom;
                    const auto* inR = blockNumInputs > 1 && blockInputs[1] != nullptr ? blockInputs[1] + inputOffset + sampleOffset + recordFrom : inL;
                    rec->buffer.addFrom (0, written, inL, todo);
                    rec->buffer.addFrom (1, written, inR, todo);
                }
                if (todo > 0)
                    rec->written.store (written + todo, std::memory_order_release);
                if (phase == LoopRecordPhase::tail && written + std::max (0, todo) >= rec->total())
                    rec->advance (LoopRecordPhase::tail, LoopRecordPhase::done);
            }
        }

        looperBeat = b1;
        looperClock.store (b1, std::memory_order_relaxed);

        // Progress for the UI
        for (size_t i = 0; i < padProgress.size(); ++i)
        {
            const auto length = padLength (i);
            float progress = 0.0f;
            if (isPlaying (i) && length > 0.0)
                progress = static_cast<float> (std::fmod (std::max (0.0, b1 - padAnchor[i]), length) / length);
            padProgress[i].store (progress, std::memory_order_relaxed);
        }
    }

    void ProjectPlayer::renderPads (Snapshot& snap, double fromBeat, int sampleOffset, int numSamples, double beatsPerSample) noexcept
    {
        if (numSamples <= 0)
            return;
        const auto* rec = loopRecording.load (std::memory_order_acquire);

        for (size_t i = 0; i < snap.pads.size(); ++i)
        {
            const auto st = static_cast<PadState> (padStates[i].load (std::memory_order_relaxed));
            if (st != PadState::playing && st != PadState::queuedStop)
                continue;

            // The source: a just-recorded loop (until the song holds its file), else the pad's audio.
            const float* srcL = nullptr;
            const float* srcR = nullptr;
            int frames = 0;
            double length = 0.0;
            const auto& play = snap.pads[i];
            if (rec != nullptr && static_cast<size_t> (rec->pad) == i
                && (rec->state() == LoopRecordPhase::tail || rec->state() == LoopRecordPhase::done))
            {
                srcL = rec->buffer.getReadPointer (0, rec->latency);
                srcR = rec->buffer.getReadPointer (1, rec->latency);
                frames = rec->lengthSamples;
                length = rec->lengthBeats;
            }
            else if (play.asset != nullptr)
            {
                const auto& src = play.asset->buffer;
                srcL = src.getReadPointer (0);
                srcR = src.getReadPointer (std::min (1, src.getNumChannels() - 1));
                frames = src.getNumSamples();
                length = play.lengthBeats;
            }
            if (srcL == nullptr || frames < 2 || length <= 0.0)
            {
                stopPad (i, fromBeat);   // nothing to play (the pad was cleared)
                continue;
            }

            const auto channel = static_cast<size_t> (play.asset != nullptr ? play.channel : 0);
            if (! snap.channels[channel].active)
                continue;
            auto& bus = buses[channel];
            auto* outL = bus.getWritePointer (0) + sampleOffset;
            auto* outR = bus.getWritePointer (1) + sampleOffset;
            const auto gain = play.asset != nullptr ? play.gain : 1.0f;
            const auto framesPerBeat = frames / length;
            const auto anchor = padAnchor[i];

            for (int s = 0; s < numSamples; ++s)
            {
                const auto beat = fromBeat + s * beatsPerSample;
                if (beat < anchor)
                    continue;
                const auto pos = std::fmod (beat - anchor, length) * framesPerBeat;
                const auto i0 = std::min (static_cast<int> (pos), frames - 1);
                const auto i1 = i0 + 1 < frames ? i0 + 1 : 0;   // wraps to the loop start
                const auto frac = static_cast<float> (pos - i0);
                outL[s] += gain * (srcL[i0] + frac * (srcL[i1] - srcL[i0]));
                outR[s] += gain * (srcR[i0] + frac * (srcR[i1] - srcR[i0]));
            }
        }
    }

    void ProjectPlayer::renderAudioClips (Snapshot& snap, double fromBeat, int sampleOffset, int numSamples,
                                          double beatsPerSample, ClipRamp ramp) noexcept
    {
        if (numSamples <= 0)
            return;

        const auto toBeat = fromBeat + numSamples * beatsPerSample;
        const auto chunkSeconds = snap.secondsAt (fromBeat);   // one tempo holds through the chunk
        const auto secondsPerSample = 60.0 / snap.tempoAt (fromBeat) * beatsPerSample;
        const bool isTailFade = ramp.total > 0 && ramp.fadeOut;

        for (const auto& clip : snap.audioClips)
        {
            if (clip.asset == nullptr)
                continue;
            const bool hasClipFx = ! clip.clipEffects.empty();
            const double effectiveEndBeat = hasClipFx ? std::max (clip.endBeat, clip.tailEndBeat) : clip.endBeat;
            const double pdcBeats = hasClipFx ? static_cast<double> (clip.fxLatencySamples) * beatsPerSample : 0.0;
            if (clip.startBeat - pdcBeats >= toBeat)
                continue;
            const bool endsAtWrap = isTailFade && clip.fadeOutBeats <= 0.0 && clip.crossfadeOutBeats <= 0.0
                                    && clip.endBeat >= fromBeat - 1.0e-6 && clip.endBeat <= toBeat + 1.0e-6;
            if (! endsAtWrap && effectiveEndBeat <= fromBeat)
                continue;
            const auto& state = snap.channels[static_cast<size_t> (clip.channel)];
            if (! state.active)
                continue;

            const auto& src = clip.asset->buffer;
            const auto srcFrames = src.getNumSamples();
            const auto srcL = src.getReadPointer (0);
            const auto srcR = src.getReadPointer (std::min (1, src.getNumChannels() - 1));
            const auto ratio = clip.asset->sampleRate;
            const auto rateRatio = sampleRate > 0.0 ? ratio / sampleRate : 1.0;
            const auto quality = resamplingQuality.load (std::memory_order_relaxed);
            auto& bus = buses[static_cast<size_t> (clip.channel)];
            auto* outL = bus.getWritePointer (0) + sampleOffset;
            auto* outR = bus.getWritePointer (1) + sampleOffset;

            if (hasClipFx && clipFxScratch.getNumSamples() >= numSamples)
            {
                auto* fxL = clipFxScratch.getWritePointer (0);
                auto* fxR = clipFxScratch.getWritePointer (1);
                juce::FloatVectorOperations::clear (fxL, numSamples);
                juce::FloatVectorOperations::clear (fxR, numSamples);

                // Pre-read by clip.fxLatencySamples so latency-inducing clip FX align sample-accurately
                // to clip.startBeat without adding latency to any other track; feed 0.0 during tail window.
                for (int i = 0; i < numSamples; ++i)
                {
                    const int iSrc = i + clip.fxLatencySamples;
                    const double beat = fromBeat + static_cast<double> (iSrc) * beatsPerSample;
                    if (beat < clip.startBeat - 1.0e-9 || (! endsAtWrap && beat >= clip.endBeat - 1.0e-9))
                        continue;
                    const double seconds = clip.offsetSeconds + (chunkSeconds + static_cast<double> (iSrc) * secondsPerSample - clip.startSeconds);
                    double pos = seconds * ratio;
                    if (clip.loop && srcFrames > 1)
                    {
                        pos = std::fmod (pos, static_cast<double> (srcFrames));
                        if (pos < 0.0)
                            pos += srcFrames;
                    }
                    if (pos < 0.0)
                        continue;
                    const int i0 = static_cast<int> (pos);
                    if (i0 >= srcFrames)
                        continue;

                    auto gain = clip.gain;
                    if (clip.fadeInBeats > 0.0 && beat < clip.startBeat + clip.fadeInBeats)
                        gain *= model::fadeCurve (clip.fadeInShape, (beat - clip.startBeat) / clip.fadeInBeats);
                    if (clip.fadeOutBeats > 0.0 && beat > clip.endBeat - clip.fadeOutBeats)
                        gain *= model::fadeCurve (clip.fadeOutShape, (clip.endBeat - beat) / clip.fadeOutBeats);
                    if (clip.crossfadeInBeats > 0.0 && beat < clip.startBeat + clip.crossfadeInBeats)
                        gain *= model::crossfadeCurve ((beat - clip.startBeat) / clip.crossfadeInBeats);
                    if (clip.crossfadeOutBeats > 0.0 && beat > clip.endBeat - clip.crossfadeOutBeats)
                        gain *= model::crossfadeCurve ((clip.endBeat - beat) / clip.crossfadeOutBeats);
                    gain = std::max (0.0f, gain);

                    const float left = gain * dsp::readAt (srcL, srcFrames, pos, clip.loop, quality, rateRatio);
                    fxL[i] = left;
                    fxR[i] = (srcR == srcL) ? left : gain * dsp::readAt (srcR, srcFrames, pos, clip.loop, quality, rateRatio);
                }

                const double tempoNow = snap.tempoAt (fromBeat);
                for (auto* rt : clip.clipEffects)
                {
                    if (rt != nullptr && rt->builtIn != nullptr)
                    {
                        rt->builtIn->setTransportBeat (fromBeat, true);
                        rt->builtIn->process (fxL, fxR, numSamples, fxL, fxR, tempoNow);
                    }
                }
                for (int i = 0; i < numSamples; ++i)
                {
                    const float l = std::isfinite (fxL[i]) ? fxL[i] : 0.0f;
                    const float r = std::isfinite (fxR[i]) ? fxR[i] : 0.0f;
                    outL[i] += l;
                    outR[i] += r;
                }
                continue;
            }

            // Half-open [start, end) in samples. The small tolerance stops rounding in beatsPerSample
            // from playing one extra sample at the end (for a looping clip, the next pass's first sample).
            const auto first = std::max (0, static_cast<int> (std::ceil ((clip.startBeat - fromBeat) / beatsPerSample - 1.0e-6)));
            const auto last = endsAtWrap
                                ? numSamples
                                : std::min (numSamples, static_cast<int> (std::ceil ((clip.endBeat - fromBeat) / beatsPerSample - 1.0e-6)));

            for (int i = first; i < last; ++i)
            {
                const auto beat = fromBeat + i * beatsPerSample;
                const auto seconds = clip.offsetSeconds + (chunkSeconds + i * secondsPerSample - clip.startSeconds);
                auto pos = seconds * ratio;
                if (clip.loop && srcFrames > 1)
                {
                    pos = std::fmod (pos, static_cast<double> (srcFrames));   // the file repeats from its start
                    if (pos < 0.0)
                        pos += srcFrames;
                }
                if (pos < 0.0)
                    continue;
                const auto i0 = static_cast<int> (pos);
                if (i0 >= srcFrames)
                    break;
                auto gain = clip.gain;
                if (clip.fadeInBeats > 0.0 && beat < clip.startBeat + clip.fadeInBeats)
                    gain *= model::fadeCurve (clip.fadeInShape, (beat - clip.startBeat) / clip.fadeInBeats);
                if (clip.fadeOutBeats > 0.0 && beat > clip.endBeat - clip.fadeOutBeats)
                    gain *= model::fadeCurve (clip.fadeOutShape, (clip.endBeat - beat) / clip.fadeOutBeats);
                if (clip.crossfadeInBeats > 0.0 && beat < clip.startBeat + clip.crossfadeInBeats)
                    gain *= model::crossfadeCurve ((beat - clip.startBeat) / clip.crossfadeInBeats);
                if (clip.crossfadeOutBeats > 0.0 && beat > clip.endBeat - clip.crossfadeOutBeats)
                    gain *= model::crossfadeCurve ((clip.endBeat - beat) / clip.crossfadeOutBeats);
                if (ramp.total > 0)
                {
                    const auto posInRamp = ramp.start + i;
                    if (posInRamp < ramp.total)
                    {
                        const auto alpha = (static_cast<float> (posInRamp) + 0.5f) / static_cast<float> (ramp.total);
                        gain *= ramp.fadeOut ? (1.0f - alpha) : alpha;
                    }
                    else if (ramp.fadeOut)
                    {
                        break;
                    }
                }
                gain = std::max (0.0f, gain);
                // A loop reads its last samples into its first; a one-shot reads silence past its ends.
                // A mono file is read once for both sides (audit M3).
                const auto left = gain * dsp::readAt (srcL, srcFrames, pos, clip.loop, quality, rateRatio);
                outL[i] += left;
                outR[i] += srcR == srcL ? left : gain * dsp::readAt (srcR, srcFrames, pos, clip.loop, quality, rateRatio);
            }
        }
    }

    void ProjectPlayer::renderMetronome (double fromBeat, double toBeat, int sampleOffset, double beatsPerSample, double beatsPerBar,
                                         bool force) noexcept
    {
        if ((! force && ! metronomeOn.load()) || sampleRate <= 0.0)
            return;

        auto& master = buses[0];
        auto* l = master.getWritePointer (0);
        auto* r = master.getWritePointer (1);
        const auto numSamples = static_cast<int> (std::llround ((toBeat - fromBeat) / beatsPerSample));
        const auto decay = std::exp (-1.0 / (0.025 * sampleRate));

        auto nextBeat = std::ceil (fromBeat - 1.0e-9);
        for (int i = 0; i < numSamples && sampleOffset + i < blockSize; ++i)
        {
            const auto beat = fromBeat + i * beatsPerSample;
            if (beat >= nextBeat)
            {
                auto barPosition = std::fmod (nextBeat, beatsPerBar);   // negative during a count-in from bar 1
                if (barPosition < -1.0e-6)
                    barPosition += beatsPerBar;
                if (std::abs (barPosition - beatsPerBar) < 1.0e-6)
                    barPosition = 0.0;
                clickFreq = barPosition < 1.0e-6 ? 1760.0 : 1320.0;
                clickEnv = 1.0;
                clickPhase = 0.0;
                nextBeat += 1.0;
            }
            if (clickEnv > 1.0e-4)
            {
                const auto s = static_cast<float> (std::sin (clickPhase) * clickEnv * 0.35);
                clickPhase += 2.0 * juce::MathConstants<double>::pi * clickFreq / sampleRate;
                clickEnv *= decay;
                l[sampleOffset + i] += s;
                r[sampleOffset + i] += s;
            }
        }
    }

    int ProjectPlayer::pluginParameterIndex (HostedPlugin& plugin, const std::string& laneParam)
    {
        const std::string prefix (pluginParamPrefix);
        if (laneParam.rfind (prefix, 0) != 0)
            return -1;
        const auto id = laneParam.substr (prefix.size());
        const auto params = plugin.parameters();
        for (size_t i = 0; i < params.size(); ++i)
            if (params[i].id == id)
                return static_cast<int> (i);
        return -1;
    }

    void ProjectPlayer::setAutomationOverride (model::Id laneId, bool overridden) noexcept
    {
        if (laneId == model::invalidId)
            return;
        for (auto& slot : automationOverrides)
            if (slot.load() == laneId)
            {
                if (! overridden)
                    slot.store (model::invalidId);
                return;
            }
        if (! overridden)
            return;
        for (auto& slot : automationOverrides)
        {
            auto expected = model::invalidId;
            if (slot.compare_exchange_strong (expected, laneId))
                return;
        }
    }

    bool ProjectPlayer::isAutomationOverridden (model::Id laneId) const noexcept
    {
        for (const auto& slot : automationOverrides)
            if (slot.load (std::memory_order_relaxed) == laneId)
                return true;
        return false;
    }

    void ProjectPlayer::setMrInstrumentTelemetryEnabled (model::Id instrument, bool enabled)
    {
        const std::lock_guard<std::mutex> lock (runtimeMutex);
        if (const auto it = instrumentCache.find (instrument); it != instrumentCache.end() && it->second->builtIn != nullptr)
            it->second->builtIn->setMrInstrumentTelemetryEnabled (enabled);
    }

    dsp::mrinstruments::Telemetry ProjectPlayer::mrInstrumentTelemetry (model::Id instrument) const
    {
        const std::lock_guard<std::mutex> lock (runtimeMutex);
        if (const auto it = instrumentCache.find (instrument); it != instrumentCache.end() && it->second->builtIn != nullptr)
            return it->second->builtIn->mrInstrumentTelemetry();
        return {};
    }

    std::shared_ptr<const AudioAsset> ProjectPlayer::drummerSound (const model::drummer::Layer& layer, std::string& error)
    {
        if (layer.file.empty())
            return layer.sound.empty() ? nullptr : factoryDrumSound (layer.sound, error);
        auto sound = loadAudio (layer.file);
        if (sound == nullptr)
            error = "cannot read the sample " + layer.file;
        return sound;
    }

    void ProjectPlayer::updateDrummerLive (model::Id instrument, const model::drummer::Kit& kit)
    {
        const FactoryDrumSession session;
        DrummerSounds sounds;
        for (const auto& pad : kit.pads)
        {
            auto& row = sounds.emplace_back();
            for (const auto& layer : pad.layers)
            {
                std::string error;
                row.push_back (drummerSound (layer, error));   // takes the lock itself
            }
        }
        const std::lock_guard<std::mutex> lock (runtimeMutex);
        if (const auto it = instrumentCache.find (instrument); it != instrumentCache.end() && it->second->drummer != nullptr)
        {
            it->second->drummerKit = kit;
            it->second->drummer->setKit (kit, std::move (sounds));
        }
    }

    DrummerHits ProjectPlayer::drummerHits (model::Id instrument) const
    {
        const std::lock_guard<std::mutex> lock (runtimeMutex);
        const auto it = instrumentCache.find (instrument);
        return it != instrumentCache.end() && it->second->drummer != nullptr ? it->second->drummer->hits() : DrummerHits {};
    }

    void ProjectPlayer::updateMrInstrumentLive (model::Id instrument, const model::instruments::MrInstrumentState& state)
    {
        const std::lock_guard<std::mutex> lock (runtimeMutex);
        if (const auto it = instrumentCache.find (instrument); it != instrumentCache.end() && it->second->builtIn != nullptr)
        {
            it->second->mrState = state;
            it->second->builtIn->setMrInstrumentState (state);
        }
    }
}
