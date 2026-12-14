#include "ClapPluginHost.h"
#include "PluginTransport.h"
#include "../project/NoteExpression.h"

#include <ms/core/Paths.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <system_error>

#if JUCE_LINUX || JUCE_BSD
 #include <poll.h>
#endif

namespace ms::engine
{
    namespace
    {
        thread_local bool isAudioThreadFlag = false;

        struct AudioThreadScope
        {
            AudioThreadScope() noexcept  { isAudioThreadFlag = true; }
            ~AudioThreadScope() noexcept { isAudioThreadFlag = false; }
        };

        const char* platformWindowApi() noexcept
        {
           #if JUCE_WINDOWS
            return CLAP_WINDOW_API_WIN32;
           #elif JUCE_MAC
            return CLAP_WINDOW_API_COCOA;
           #else
            return CLAP_WINDOW_API_X11;
           #endif
        }

        /** A .clap on macOS is a bundle folder; elsewhere it is the shared library itself. */
        std::filesystem::path resolveBinary (const std::filesystem::path& clapPath)
        {
            std::error_code ec;
            if (! std::filesystem::is_directory (clapPath, ec))
                return clapPath;

            const auto macosDir = clapPath / "Contents" / "MacOS";
            for (const auto& entry : std::filesystem::directory_iterator (macosDir, ec))
                if (entry.is_regular_file (ec))
                    return entry.path();

            return {};
        }

        bool hasFeature (const clap_plugin_descriptor_t* d, const char* feature) noexcept
        {
            if (d == nullptr || d->features == nullptr)
                return false;
            for (auto* f = d->features; *f != nullptr; ++f)
                if (std::strcmp (*f, feature) == 0)
                    return true;
            return false;
        }

        std::string orEmpty (const char* s) { return s != nullptr ? std::string (s) : std::string(); }
    }

    //==============================================================================
    struct ClapPluginHost::Module
    {
        juce::DynamicLibrary library;
        const clap_plugin_entry_t* entry = nullptr;

        ~Module()
        {
            if (entry != nullptr)
                entry->deinit();
            library.close();
        }
    };

    //==============================================================================
    class ClapPluginHost::PluginTimer final : public juce::Timer
    {
    public:
        PluginTimer (ClapPluginHost& o, clap_id i) : owner (o), id (i) {}
        void timerCallback() override
        {
            if (owner.timerExt != nullptr)
                owner.timerExt->on_timer (owner.plugin, id);
        }
    private:
        ClapPluginHost& owner;
        clap_id id;
    };

    class ClapPluginHost::MainThreadPoller final : public juce::Timer
    {
    public:
        explicit MainThreadPoller (ClapPluginHost& o) : owner (o) { startTimerHz (60); }
        void timerCallback() override;
    private:
        ClapPluginHost& owner;
    };

    //==============================================================================
    class ClapPluginHost::Editor final : public juce::Component
    {
    public:
        Editor (ClapPluginHost& o, const char* windowApi) : owner (o), api (windowApi)
        {
            owner.editor = this;
            std::uint32_t w = 400, h = 300;
            owner.guiExt->get_size (owner.plugin, &w, &h);
            setSize (static_cast<int> (w), static_cast<int> (h));
            setOpaque (true);
        }

        ~Editor() override { detach(); }

        /** Ends the plugin's GUI and forgets the plugin. Called by the editor's destructor, or by
            the plugin's destructor when the editor outlives it (audit H9): afterwards this
            component is an empty black panel and never touches the plugin again. */
        void detach()
        {
            if (orphaned)
                return;
            if (attached)
                owner.guiExt->hide (owner.plugin);
            owner.guiExt->destroy (owner.plugin);
            owner.editor = nullptr;
            orphaned = true;
            attached = false;
        }

        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }

        void parentHierarchyChanged() override { attachIfPossible(); }

        void resized() override
        {
            if (! orphaned && attached && ! resizingFromPlugin && owner.guiExt->can_resize (owner.plugin))
            {
                auto w = static_cast<std::uint32_t> (getWidth());
                auto h = static_cast<std::uint32_t> (getHeight());
                owner.guiExt->adjust_size (owner.plugin, &w, &h);
                owner.guiExt->set_size (owner.plugin, w, h);
            }
        }

        void resizeFromPlugin (std::uint32_t w, std::uint32_t h)
        {
            const juce::ScopedValueSetter<bool> svs (resizingFromPlugin, true);
            setSize (static_cast<int> (w), static_cast<int> (h));
            if (! orphaned)
                owner.guiExt->set_size (owner.plugin, w, h);
        }

    private:
        void attachIfPossible()
        {
            if (attached || orphaned)
                return;

            auto* peer = getPeer();
            if (peer == nullptr)
                return;

            clap_window_t window {};
            window.api = api;
           #if JUCE_WINDOWS
            window.win32 = peer->getNativeHandle();
           #elif JUCE_MAC
            window.cocoa = peer->getNativeHandle();
           #else
            window.x11 = static_cast<clap_xwnd> (reinterpret_cast<juce::pointer_sized_uint> (peer->getNativeHandle()));
           #endif

            if (owner.guiExt->set_parent (owner.plugin, &window))
            {
                owner.guiExt->show (owner.plugin);
                attached = true;
            }
        }

        ClapPluginHost& owner;
        const char* api;
        bool attached = false;
        bool resizingFromPlugin = false;
        bool orphaned = false;   // the plugin is gone (or its GUI ended): owner must not be used
    };

    void ClapPluginHost::MainThreadPoller::timerCallback()
    {
        if (owner.plugin == nullptr)
            return;

        if (owner.callbackRequested.exchange (false))
            owner.plugin->on_main_thread (owner.plugin);

        if (const auto size = owner.pendingResize.exchange (0); size != 0 && owner.editor != nullptr)
            owner.editor->resizeFromPlugin (static_cast<std::uint32_t> (size >> 32), static_cast<std::uint32_t> (size & 0xffffffffu));
    }

    //==============================================================================
    // Host-side extension tables. Each callback recovers the ClapPluginHost from host_data.
    struct ClapPluginHost::HostCallbacks
    {
        static const void* getExtension (const clap_host_t* h, const char* id)
        {
            if (std::strcmp (id, CLAP_EXT_THREAD_CHECK) == 0)   return &threadCheck;
            if (std::strcmp (id, CLAP_EXT_LOG) == 0)            return &log;
            if (std::strcmp (id, CLAP_EXT_PARAMS) == 0)         return &params;
            if (std::strcmp (id, CLAP_EXT_LATENCY) == 0)        return &latency;
            if (std::strcmp (id, CLAP_EXT_GUI) == 0)            return &gui;
            if (std::strcmp (id, CLAP_EXT_STATE) == 0)          return &state;
            if (std::strcmp (id, CLAP_EXT_AUDIO_PORTS) == 0)    return &audioPorts;
            if (std::strcmp (id, CLAP_EXT_NOTE_PORTS) == 0)     return &notePorts;
            if (std::strcmp (id, CLAP_EXT_TIMER_SUPPORT) == 0)  return &timerSupport;
           #if JUCE_LINUX || JUCE_BSD
            if (std::strcmp (id, CLAP_EXT_POSIX_FD_SUPPORT) == 0) return &fdSupport;
           #endif
            juce::ignoreUnused (h);
            return nullptr;
        }

        static void requestRestart (const clap_host_t*)  {}  // Not supported in spike 2 (documented).
        static void requestProcess (const clap_host_t*)  {}  // We always process while active.
        static void requestCallback (const clap_host_t* h) { from (h).callbackRequested.store (true); }

        static inline const clap_host_thread_check_t threadCheck {
            [] (const clap_host_t* h) { return from (h).isMainThread(); },
            [] (const clap_host_t*)   { return isAudioThreadFlag; }
        };

        static inline const clap_host_log_t log {
            [] (const clap_host_t*, clap_log_severity severity, const char* msg)
            {
                // Never log from the audio thread (allocation, I/O).
                if (! isAudioThreadFlag && msg != nullptr)
                    juce::Logger::writeToLog ("[CLAP " + juce::String (static_cast<int> (severity)) + "] " + juce::String::fromUTF8 (msg));
            }
        };

        static inline const clap_host_params_t params {
            [] (const clap_host_t*, clap_param_rescan_flags) {},
            [] (const clap_host_t*, clap_id, clap_param_clear_flags) {},
            [] (const clap_host_t*) {}  // flush happens on the next process() call
        };

        static inline const clap_host_latency_t latency { [] (const clap_host_t* h) { from (h).latencyChanged.store (true); } };

        static inline const clap_host_gui_t gui {
            [] (const clap_host_t*) {},
            [] (const clap_host_t* h, std::uint32_t w, std::uint32_t hgt)
            {
                if (w == 0 || hgt == 0)
                    return false;
                from (h).pendingResize.store ((static_cast<std::uint64_t> (w) << 32) | hgt);
                return true;
            },
            [] (const clap_host_t*) { return false; },
            [] (const clap_host_t*) { return false; },
            [] (const clap_host_t*, bool) {}
        };

        static inline const clap_host_state_t state { [] (const clap_host_t*) {} };

        static inline const clap_host_audio_ports_t audioPorts {
            [] (const clap_host_t*, std::uint32_t) { return false; },
            [] (const clap_host_t*, std::uint32_t) {}
        };

        static inline const clap_host_note_ports_t notePorts {
            [] (const clap_host_t*) -> std::uint32_t { return CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI; },
            [] (const clap_host_t*, std::uint32_t) {}
        };

        static inline const clap_host_timer_support_t timerSupport {
            [] (const clap_host_t* h, std::uint32_t periodMs, clap_id* id) { return from (h).registerTimer (periodMs, id); },
            [] (const clap_host_t* h, clap_id id) { return from (h).unregisterTimer (id); }
        };

       #if JUCE_LINUX || JUCE_BSD
        static short toPollMask (clap_posix_fd_flags_t flags)
        {
            short mask = 0;
            if (flags & CLAP_POSIX_FD_READ)  mask |= POLLIN;
            if (flags & CLAP_POSIX_FD_WRITE) mask |= POLLOUT;
            if (flags & CLAP_POSIX_FD_ERROR) mask |= POLLERR;
            return mask;
        }

        static bool registerFd (const clap_host_t* h, int fd, clap_posix_fd_flags_t flags)
        {
            auto& self = from (h);
            juce::LinuxEventLoop::registerFdCallback (fd, [&self, flags] (int f)
            {
                if (self.fdExt != nullptr)
                    self.fdExt->on_fd (self.plugin, f, flags);
            }, toPollMask (flags));
            if (std::find (self.registeredFds.begin(), self.registeredFds.end(), fd) == self.registeredFds.end())
                self.registeredFds.push_back (fd);
            return true;
        }

        static bool unregisterFd (const clap_host_t* h, int fd)
        {
            auto& self = from (h);
            juce::LinuxEventLoop::unregisterFdCallback (fd);
            self.registeredFds.erase (std::remove (self.registeredFds.begin(), self.registeredFds.end(), fd), self.registeredFds.end());
            return true;
        }

        static inline const clap_host_posix_fd_support_t fdSupport {
            registerFd,
            [] (const clap_host_t* h, int fd, clap_posix_fd_flags_t flags)
            {
                juce::LinuxEventLoop::unregisterFdCallback (fd);
                return registerFd (h, fd, flags);
            },
            unregisterFd
        };
       #endif
    };

    //==============================================================================
    ClapPluginHost& ClapPluginHost::from (const clap_host_t* h) noexcept
    {
        return *static_cast<ClapPluginHost*> (h->host_data);
    }

    bool ClapPluginHost::isMainThread() const noexcept
    {
        return std::this_thread::get_id() == mainThreadId;
    }

    std::unique_ptr<ClapPluginHost> ClapPluginHost::load (const std::filesystem::path& file, std::string& error, PluginRole prefer)
    {
        std::unique_ptr<ClapPluginHost> self (new ClapPluginHost());
        self->mainThreadId = std::this_thread::get_id();

        const auto binary = resolveBinary (file);
        if (binary.empty())
        {
            error = "Not a valid CLAP bundle: " + core::pathToUtf8 (file);
            return nullptr;
        }

        auto module = std::make_shared<Module>();
        if (! module->library.open (juce::String::fromUTF8 (core::pathToUtf8 (binary).c_str())))
        {
            error = "Could not load the plugin library: " + core::pathToUtf8 (binary);
            return nullptr;
        }

        auto* entry = static_cast<const clap_plugin_entry_t*> (module->library.getFunction ("clap_entry"));
        if (entry == nullptr || ! clap_version_is_compatible (entry->clap_version))
        {
            error = "Not a compatible CLAP plugin (missing clap_entry or unsupported version).";
            return nullptr;
        }

        if (! entry->init (core::pathToUtf8 (file).c_str()))
        {
            error = "The plugin failed to initialise.";
            return nullptr;
        }
        module->entry = entry;

        auto* factory = static_cast<const clap_plugin_factory_t*> (entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
        if (factory == nullptr || factory->get_plugin_count (factory) == 0)
        {
            error = "The CLAP file contains no plugins.";
            return nullptr;
        }

        const auto count = factory->get_plugin_count (factory);
        const clap_plugin_descriptor_t* chosen = nullptr;
        const bool wantInstrument = prefer == PluginRole::instrument;
        for (std::uint32_t i = 0; i < count && chosen == nullptr; ++i)
            if (auto* d = factory->get_plugin_descriptor (factory, i); d != nullptr && hasFeature (d, CLAP_PLUGIN_FEATURE_INSTRUMENT) == wantInstrument)
                chosen = d;
        if (chosen == nullptr)
            chosen = factory->get_plugin_descriptor (factory, 0);
        if (chosen == nullptr || chosen->id == nullptr)
        {
            error = "The CLAP plugin has no valid descriptor.";
            return nullptr;
        }

        self->host.clap_version = CLAP_VERSION;
        self->host.host_data = self.get();
        self->host.name = "Music Studio";
        self->host.vendor = "Music Studio";
        self->host.url = "";
        self->host.version = MS_HOST_VERSION;   // the app version, from CMakeLists.txt
        self->host.get_extension = HostCallbacks::getExtension;
        self->host.request_restart = HostCallbacks::requestRestart;
        self->host.request_process = HostCallbacks::requestProcess;
        self->host.request_callback = HostCallbacks::requestCallback;

        self->inEvents.ctx = self.get();
        self->inEvents.size = [] (const clap_input_events_t* list) { return static_cast<const ClapPluginHost*> (list->ctx)->eventCount; };
        self->inEvents.get = [] (const clap_input_events_t* list, std::uint32_t index) -> const clap_event_header_t*
        {
            auto* s = static_cast<const ClapPluginHost*> (list->ctx);
            return index < s->eventCount ? &s->events[index].header : nullptr;
        };
        self->outEvents.ctx = self.get();
        self->outEvents.try_push = [] (const clap_output_events_t*, const clap_event_header_t*) { return true; };  // ignored for now

        self->module = module;  // keep the library loaded for the plugin's lifetime
        self->descriptor = chosen;
        self->plugin = factory->create_plugin (factory, &self->host, chosen->id);

        if (self->plugin == nullptr || ! self->plugin->init (self->plugin))
        {
            if (self->plugin != nullptr)
                self->plugin->destroy (self->plugin);
            self->plugin = nullptr;
            error = "The plugin could not be created.";
            return nullptr;
        }

        auto ext = [&self] (const char* id) { return self->plugin->get_extension (self->plugin, id); };
        self->audioPortsExt = static_cast<const clap_plugin_audio_ports_t*> (ext (CLAP_EXT_AUDIO_PORTS));
        self->notePortsExt = static_cast<const clap_plugin_note_ports_t*> (ext (CLAP_EXT_NOTE_PORTS));
        self->guiExt = static_cast<const clap_plugin_gui_t*> (ext (CLAP_EXT_GUI));
        self->latencyExt = static_cast<const clap_plugin_latency_t*> (ext (CLAP_EXT_LATENCY));
        self->timerExt = static_cast<const clap_plugin_timer_support_t*> (ext (CLAP_EXT_TIMER_SUPPORT));
        self->fdExt = static_cast<const clap_plugin_posix_fd_support_t*> (ext (CLAP_EXT_POSIX_FD_SUPPORT));
        self->stateExt = static_cast<const clap_plugin_state_t*> (ext (CLAP_EXT_STATE));
        self->paramsExt = static_cast<const clap_plugin_params_t*> (ext (CLAP_EXT_PARAMS));
        self->queryParameters();

        if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
            self->poller = std::make_unique<MainThreadPoller> (*self);

        return self;
    }

    ClapPluginHost::~ClapPluginHost()
    {
        // The editor should be destroyed first. If it is still open, end the plugin's GUI now and
        // cut the editor loose, so closing its window later cannot reach a destroyed plugin
        // (a jassert alone vanishes in release builds; audit H9).
        jassert (editor == nullptr);
        if (editor != nullptr)
            editor->detach();

        poller.reset();
        release();
        timers.clear();

       #if JUCE_LINUX || JUCE_BSD
        for (auto fd : registeredFds)
            juce::LinuxEventLoop::unregisterFdCallback (fd);
       #endif
        registeredFds.clear();

        if (plugin != nullptr)
            plugin->destroy (plugin);
        plugin = nullptr;
        module.reset();  // deinit + unload after the plugin is gone
    }

    PluginInfo ClapPluginHost::info() const
    {
        PluginInfo i;
        i.name = orEmpty (descriptor->name);
        i.vendor = orEmpty (descriptor->vendor);
        i.version = orEmpty (descriptor->version);
        i.format = "CLAP";
        if (descriptor->id != nullptr && *descriptor->id != 0)
            i.stableId = std::string ("clap:") + descriptor->id;
        if (descriptor->features != nullptr && descriptor->features[0] != nullptr)
            i.category = descriptor->features[0];
        i.isInstrument = hasFeature (descriptor, CLAP_PLUGIN_FEATURE_INSTRUMENT);
        i.hasEditor = guiExt != nullptr && guiExt->is_api_supported (plugin, platformWindowApi(), false);
        i.latencySamples = active && latencyExt != nullptr ? static_cast<int> (latencyExt->get (plugin)) : 0;
        i.hasSidechainInput = audioPortsExt != nullptr && audioPortsExt->count (plugin, true) > 1;
        return i;
    }

    void ClapPluginHost::queryPorts()
    {
        auto setup = [this] (bool isInput, std::vector<PortBuffers>& ports, std::vector<clap_audio_buffer_t>& clapBuffers)
        {
            ports.clear();
            clapBuffers.clear();

            const auto count = audioPortsExt != nullptr ? audioPortsExt->count (plugin, isInput) : 0u;
            ports.resize (count);

            for (std::uint32_t i = 0; i < count; ++i)
            {
                clap_audio_port_info_t portInfo {};
                const auto channels = audioPortsExt->get (plugin, i, isInput, &portInfo) ? portInfo.channel_count : 2u;

                auto& port = ports[i];
                port.channelData.assign (channels, std::vector<float> (static_cast<size_t> (maxBlock), 0.0f));
                for (auto& ch : port.channelData)
                    port.channelPointers.push_back (ch.data());
            }

            for (auto& port : ports)
            {
                clap_audio_buffer_t b {};
                b.data32 = port.channelPointers.data();
                b.channel_count = static_cast<std::uint32_t> (port.channelPointers.size());
                clapBuffers.push_back (b);
            }
        };

        setup (true, inputPorts, clapInputs);
        setup (false, outputPorts, clapOutputs);

        // The key (sidechain) goes to the first input after the main one (audit H6).
        sidechainPort = inputPorts.size() > 1 && ! inputPorts[1].channelPointers.empty() ? 1 : -1;

        sendClapNotes = false;
        sendMidi = false;
        if (notePortsExt != nullptr && notePortsExt->count (plugin, true) > 0)
        {
            clap_note_port_info_t noteInfo {};
            if (notePortsExt->get (plugin, 0, true, &noteInfo))
            {
                sendClapNotes = (noteInfo.supported_dialects & CLAP_NOTE_DIALECT_CLAP) != 0;
                sendMidi = ! sendClapNotes && (noteInfo.supported_dialects & CLAP_NOTE_DIALECT_MIDI) != 0;
            }
        }
    }

    bool ClapPluginHost::prepare (double sampleRate, int maximumBlockSize, std::string& error)
    {
        release();

        maxBlock = maximumBlockSize;
        activeSampleRate = sampleRate;
        queryPorts();

        if (outputPorts.empty())
        {
            error = "This plugin has no audio outputs.";
            return false;
        }

        if (! plugin->activate (plugin, sampleRate, 1, static_cast<std::uint32_t> (maximumBlockSize)))
        {
            error = "The plugin refused to activate at this sample rate or buffer size.";
            return false;
        }

        active = true;
        processing = false;
        steadyTime = 0;
        return true;
    }

    void ClapPluginHost::release()
    {
        if (! active)
            return;

        if (processing)
        {
            // Audio is stopped, so this thread takes the audio-thread role for the call.
            const AudioThreadScope scope;
            plugin->stop_processing (plugin);
            processing = false;
        }

        plugin->deactivate (plugin);
        active = false;
    }

    void ClapPluginHost::queryParameters()
    {
        paramInfos.clear();
        if (paramsExt == nullptr || paramsExt->count == nullptr || paramsExt->get_info == nullptr)
            return;
        const auto count = paramsExt->count (plugin);
        for (std::uint32_t i = 0; i < count && paramInfos.size() < 4096; ++i)
        {
            clap_param_info_t info {};
            if (! paramsExt->get_info (plugin, i, &info))
                continue;
            if ((info.flags & CLAP_PARAM_IS_AUTOMATABLE) == 0 || (info.flags & CLAP_PARAM_IS_READONLY) != 0
                || ! (info.max_value > info.min_value))
                continue;
            const auto stepped = (info.flags & CLAP_PARAM_IS_STEPPED) != 0;
            const auto steps = stepped ? static_cast<int> (std::llround (info.max_value - info.min_value)) + 1 : 0;
            paramInfos.push_back ({ info.id, info.cookie, info.min_value, info.max_value, info.default_value, steps,
                                    std::string (info.name, strnlen (info.name, CLAP_NAME_SIZE)) });
        }
        pendingParams = std::make_unique<std::atomic<float>[]> (paramInfos.size());
        for (size_t i = 0; i < paramInfos.size(); ++i)
            pendingParams[i].store (std::numeric_limits<float>::quiet_NaN());
    }

    std::vector<PluginParameter> ClapPluginHost::parameters()
    {
        std::vector<PluginParameter> list;
        for (const auto& p : paramInfos)
            list.push_back ({ std::to_string (p.id), p.name, static_cast<float> ((p.def - p.min) / (p.max - p.min)), p.steps });
        return list;
    }

    float ClapPluginHost::parameterValue (int index)
    {
        if (index < 0 || index >= static_cast<int> (paramInfos.size()) || paramsExt == nullptr || paramsExt->get_value == nullptr)
            return 0.0f;
        const auto& p = paramInfos[static_cast<size_t> (index)];
        double value = p.def;
        if (! paramsExt->get_value (plugin, p.id, &value))
            value = p.def;
        return static_cast<float> (std::clamp ((value - p.min) / (p.max - p.min), 0.0, 1.0));
    }

    void ClapPluginHost::setTransport (const HostTransport& transport) noexcept
    {
        transportEvent = transport::toClap (transport);
        hasTransport = true;
    }

    void ClapPluginHost::setSidechain (const float* left, const float* right) noexcept
    {
        sidechainLeft = left;
        sidechainRight = right != nullptr ? right : left;
    }

    void ClapPluginHost::setParameter (int index, float normalized) noexcept
    {
        if (index < 0 || index >= static_cast<int> (paramInfos.size()) || std::isnan (normalized))
            return;
        pendingParams[static_cast<size_t> (index)].store (std::clamp (normalized, 0.0f, 1.0f), std::memory_order_relaxed);
        anyParamPending.store (true, std::memory_order_release);
    }

    bool ClapPluginHost::buildEvents (const juce::MidiBuffer& midi, int numSamples) noexcept
    {
        eventCount = 0;

        // Parameter changes first, at the start of the block (events must be in time order).
        if (anyParamPending.exchange (false, std::memory_order_acquire))
            for (size_t i = 0; i < paramInfos.size(); ++i)
            {
                if (eventCount >= maxParamEvents)
                {
                    anyParamPending.store (true, std::memory_order_relaxed);   // the rest go next block
                    break;
                }
                const auto normalized = pendingParams[i].exchange (std::numeric_limits<float>::quiet_NaN(), std::memory_order_relaxed);
                if (std::isnan (normalized))
                    continue;
                const auto& info = paramInfos[i];
                auto value = info.min + static_cast<double> (normalized) * (info.max - info.min);
                if (info.steps > 0)
                    value = std::round (value);
                auto& e = events[eventCount++];
                e.param = {};
                e.param.header = { sizeof (clap_event_param_value_t), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
                e.param.param_id = info.id;
                e.param.cookie = info.cookie;
                e.param.note_id = -1;
                e.param.port_index = -1;
                e.param.channel = -1;
                e.param.key = -1;
                e.param.value = value;
            }

        if (! sendClapNotes && ! sendMidi)
            return eventCount > 0;

        for (const auto meta : midi)
        {
            if (eventCount >= maxEvents)
                break;
            if (meta.numBytes == expression::messageBytes)
            {
                // The player's per-note properties (ADR-0068) for the next note on a key: CLAP note expressions.
                const auto* x = meta.data;
                if (sendClapNotes && x[0] == 0xf0 && x[1] == expression::manufacturer && x[2] == expression::tag && x[4] < 128)
                {
                    const auto type = static_cast<int> (x[3]);
                    if (type >= static_cast<int> (expression::Type::pan) && type <= static_cast<int> (expression::Type::modY))
                    {
                        auto& p = pendingExpressions[x[4]];
                        p.value[static_cast<size_t> (type - 1)] = static_cast<float> ((x[6] << 7) | x[7]) / 16383.0f;
                        p.mask = static_cast<std::uint8_t> (p.mask | (1u << (type - 1)));
                    }
                }
                continue;
            }
            if (meta.numBytes < 1 || meta.numBytes > 3)
                continue;

            const auto* d = meta.data;
            const auto status = d[0] & 0xf0;
            const auto time = static_cast<std::uint32_t> (std::clamp (meta.samplePosition, 0, numSamples - 1));
            const bool noteOn = status == 0x90 && meta.numBytes == 3 && d[2] > 0;
            const bool noteOff = (status == 0x80 || (status == 0x90 && meta.numBytes == 3 && d[2] == 0)) && meta.numBytes == 3;

            auto& e = events[eventCount];

            if (sendClapNotes && (noteOn || noteOff))
            {
                e.note = {};
                e.note.header = { sizeof (clap_event_note_t), time, CLAP_CORE_EVENT_SPACE_ID,
                                  static_cast<std::uint16_t> (noteOn ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF), 0 };
                e.note.note_id = -1;
                e.note.port_index = 0;
                e.note.channel = static_cast<std::int16_t> (d[0] & 0x0f);
                e.note.key = static_cast<std::int16_t> (d[1]);
                e.note.velocity = d[2] / 127.0;
                if (noteOn && pendingExpressions[d[1] & 0x7f].mask != 0)
                {
                    // Right after its note-on, addressed by key and channel (note id -1 matches them).
                    auto& pending = pendingExpressions[d[1] & 0x7f];
                    static constexpr clap_note_expression ids[4] { CLAP_NOTE_EXPRESSION_PAN, CLAP_NOTE_EXPRESSION_TUNING,
                                                                   CLAP_NOTE_EXPRESSION_BRIGHTNESS, CLAP_NOTE_EXPRESSION_PRESSURE };
                    for (size_t k = 0; k < 4 && eventCount + 1 < maxEvents; ++k)
                    {
                        if ((pending.mask & (1u << k)) == 0)
                            continue;
                        auto& x = events[++eventCount];
                        x.expression = {};
                        x.expression.header = { sizeof (clap_event_note_expression_t), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_EXPRESSION, 0 };
                        x.expression.expression_id = ids[k];
                        x.expression.note_id = -1;
                        x.expression.port_index = 0;
                        x.expression.channel = e.note.channel;
                        x.expression.key = e.note.key;
                        // Tuning is in semitones (our fine pitch spans one each way); the others are 0..1.
                        x.expression.value = k == 1 ? (pending.value[k] - 0.5) * 2.0 : static_cast<double> (pending.value[k]);
                    }
                    pending = {};
                }
            }
            else
            {
                e.midi = {};
                e.midi.header = { sizeof (clap_event_midi_t), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0 };
                e.midi.port_index = 0;
                for (int i = 0; i < meta.numBytes; ++i)
                    e.midi.data[i] = d[i];
            }

            ++eventCount;
        }

        return eventCount > 0;
    }

    void ClapPluginHost::process (float* const* channels, int numChannels, int numSamples, const juce::MidiBuffer& midi) noexcept
    {
        if (! active || numSamples <= 0 || numSamples > maxBlock)
            return;

        const AudioThreadScope scope;

        if (! processing)
        {
            processing = plugin->start_processing (plugin);
            if (! processing)
                return;
        }

        buildEvents (midi, numSamples);

        const auto n = static_cast<size_t> (numSamples);
        for (size_t p = 0; p < inputPorts.size(); ++p)
            for (size_t ch = 0; ch < inputPorts[p].channelPointers.size(); ++ch)
            {
                auto* dest = inputPorts[p].channelPointers[ch];
                if (p == 0 && static_cast<int> (ch) < numChannels)
                    std::copy (channels[ch], channels[ch] + n, dest);
                else if (static_cast<int> (p) == sidechainPort && sidechainLeft != nullptr)
                {
                    const auto channelCount = inputPorts[p].channelPointers.size();
                    if (channelCount == 1)      // mono key: the average of left and right
                        for (size_t i = 0; i < n; ++i)
                            dest[i] = 0.5f * (sidechainLeft[i] + sidechainRight[i]);
                    else
                        std::copy_n (ch % 2 == 0 ? sidechainLeft : sidechainRight, n, dest);
                }
                else
                    std::fill (dest, dest + n, 0.0f);
            }
        sidechainLeft = sidechainRight = nullptr;   // one block only

        for (auto& port : outputPorts)
            for (auto* ch : port.channelPointers)
                std::fill (ch, ch + n, 0.0f);

        clap_process_t proc {};
        proc.steady_time = steadyTime;
        proc.frames_count = static_cast<std::uint32_t> (numSamples);
        proc.transport = hasTransport ? &transportEvent : nullptr;   // audit H2
        proc.audio_inputs = clapInputs.data();
        proc.audio_outputs = clapOutputs.data();
        proc.audio_inputs_count = static_cast<std::uint32_t> (clapInputs.size());
        proc.audio_outputs_count = static_cast<std::uint32_t> (clapOutputs.size());
        proc.in_events = &inEvents;
        proc.out_events = &outEvents;

        const auto status = plugin->process (plugin, &proc);
        steadyTime += numSamples;

        const auto& main = outputPorts.front().channelPointers;
        constexpr float ceiling = 16.0f;   // +24 dBFS: preserves float headroom while blocking NaN/Inf blow-ups
        for (int ch = 0; ch < numChannels; ++ch)
        {
            if (status == CLAP_PROCESS_ERROR || main.empty())
                std::fill (channels[ch], channels[ch] + n, 0.0f);
            else
            {
                const auto* src = main[std::min (static_cast<size_t> (ch), main.size() - 1)];
                auto* dst = channels[ch];
                for (size_t i = 0; i < n; ++i)
                {
                    const auto s = src[i];
                    dst[i] = std::isfinite (s) ? std::clamp (s, -ceiling, ceiling) : 0.0f;
                }
            }
        }
    }

    std::unique_ptr<juce::Component> ClapPluginHost::createEditor()
    {
        if (guiExt == nullptr || editor != nullptr)
            return nullptr;

        const auto* api = platformWindowApi();
        if (! guiExt->is_api_supported (plugin, api, false) || ! guiExt->create (plugin, api, false))
            return nullptr;

        return std::make_unique<Editor> (*this, api);
    }

    bool ClapPluginHost::saveState (std::vector<std::uint8_t>& out)
    {
        out.clear();
        if (stateExt == nullptr || stateExt->save == nullptr)
            return false;

        clap_ostream_t stream {};
        stream.ctx = &out;
        stream.write = [] (const clap_ostream_t* st, const void* data, std::uint64_t size) -> std::int64_t
        {
            auto& bytes = *static_cast<std::vector<std::uint8_t>*> (st->ctx);
            if (size > maxStateBytes - std::min<std::uint64_t> (bytes.size(), maxStateBytes))
                return -1;  // refuse absurd states instead of exhausting memory
            const auto* p = static_cast<const std::uint8_t*> (data);
            bytes.insert (bytes.end(), p, p + size);
            return static_cast<std::int64_t> (size);
        };
        if (! stateExt->save (plugin, &stream))
        {
            out.clear();
            return false;
        }
        return true;
    }

    bool ClapPluginHost::loadState (const std::vector<std::uint8_t>& data)
    {
        if (stateExt == nullptr || stateExt->load == nullptr)
            return false;

        struct Reader { const std::vector<std::uint8_t>* bytes; std::size_t pos; } reader { &data, 0 };
        clap_istream_t stream {};
        stream.ctx = &reader;
        stream.read = [] (const clap_istream_t* st, void* buffer, std::uint64_t size) -> std::int64_t
        {
            auto& r = *static_cast<Reader*> (st->ctx);
            const auto n = static_cast<std::size_t> (std::min<std::uint64_t> (size, r.bytes->size() - r.pos));
            if (n > 0)   // n == 0 means end of stream (and an empty state has no data pointer to copy from)
                std::memcpy (buffer, r.bytes->data() + r.pos, n);
            r.pos += n;
            return static_cast<std::int64_t> (n);
        };
        return stateExt->load (plugin, &stream);
    }

    bool ClapPluginHost::registerTimer (std::uint32_t periodMs, clap_id* id)
    {
        if (id == nullptr || juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            return false;

        const auto newId = nextTimerId++;
        auto timer = std::make_unique<PluginTimer> (*this, newId);
        timer->startTimer (static_cast<int> (std::max<std::uint32_t> (periodMs, 1)));
        timers[newId] = std::move (timer);
        *id = newId;
        return true;
    }

    bool ClapPluginHost::unregisterTimer (clap_id id)
    {
        return timers.erase (id) > 0;
    }
}
