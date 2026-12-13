// Minimal CLAP audio effect used only by the host tests (audit H2). Not shipped.
// Passes stereo audio through and remembers the transport of the last block it processed.
// It has a second stereo input, "Key" (audit H6): the output is the main input plus the key.
// Its state (clap.state) is that record, so a test can read what the host sent:
//   "MSTP", then uint32 flags (0xffffffff = no transport given), double tempo,
//   double song position in beats, double bar start in beats, int32 bar number,
//   uint16 numerator, uint16 denominator, double song position in seconds.
// Loading a state is accepted and ignored.
//
// The same file also holds "MS Latency Synth" (audit H5), an instrument that reports 480 samples of
// latency and plays a constant 0.25 on both channels from 480 samples after a note on until 480
// samples after the note off, the way a look-ahead synth sounds late by its reported latency.

#include <clap/clap.h>

#include <cstdint>
#include <cstring>

namespace
{
    struct Probe
    {
        clap_plugin_t plugin {};
        std::uint32_t flags = 0xffffffffu;
        double tempo = 0.0, beats = 0.0, barStart = 0.0, seconds = 0.0;
        std::int32_t bar = 0;
        std::uint16_t num = 0, denom = 0;
    };

    Probe& self (const clap_plugin_t* p) { return *static_cast<Probe*> (p->plugin_data); }

    const char* const features[] = { CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_UTILITY, nullptr };
    const clap_plugin_descriptor_t descriptor = {
        CLAP_VERSION_INIT, "com.musicstudio.test.transportprobe", "MS Transport Probe", "Music Studio Tests",
        "", "", "", "1.0.0", "Test fixture", features
    };

    uint32_t portsCount (const clap_plugin_t*, bool isInput) { return isInput ? 2 : 1; }
    bool portsGet (const clap_plugin_t*, uint32_t index, bool isInput, clap_audio_port_info_t* info)
    {
        if (index > (isInput ? 1u : 0u))
            return false;
        info->id = index;
        std::strncpy (info->name, index == 1 ? "Key" : isInput ? "In" : "Out", CLAP_NAME_SIZE);
        info->flags = index == 0 ? CLAP_AUDIO_PORT_IS_MAIN : 0;
        info->channel_count = 2;
        info->port_type = CLAP_PORT_STEREO;
        info->in_place_pair = CLAP_INVALID_ID;
        return true;
    }
    const clap_plugin_audio_ports_t audioPorts = { portsCount, portsGet };

    bool stateSave (const clap_plugin_t* p, const clap_ostream_t* stream)
    {
        const auto& s = self (p);
        unsigned char bytes[4 + 4 + 8 + 8 + 8 + 4 + 2 + 2 + 8] {};
        unsigned char* w = bytes;
        auto put = [&w] (const void* v, std::size_t n) { std::memcpy (w, v, n); w += n; };
        put ("MSTP", 4);
        put (&s.flags, 4);
        put (&s.tempo, 8);
        put (&s.beats, 8);
        put (&s.barStart, 8);
        put (&s.bar, 4);
        put (&s.num, 2);
        put (&s.denom, 2);
        put (&s.seconds, 8);
        return stream->write (stream, bytes, sizeof (bytes)) == static_cast<int64_t> (sizeof (bytes));
    }
    bool stateLoad (const clap_plugin_t*, const clap_istream_t*) { return true; }
    const clap_plugin_state_t state = { stateSave, stateLoad };

    bool init (const clap_plugin_t*) { return true; }
    void destroy (const clap_plugin_t* p) { delete &self (p); }
    bool activate (const clap_plugin_t*, double, uint32_t, uint32_t) { return true; }
    void deactivate (const clap_plugin_t*) {}
    bool startProcessing (const clap_plugin_t*) { return true; }
    void stopProcessing (const clap_plugin_t*) {}
    void reset (const clap_plugin_t*) {}

    clap_process_status process (const clap_plugin_t* p, const clap_process_t* proc)
    {
        auto& s = self (p);
        if (const auto* t = proc->transport)
        {
            s.flags = t->flags;
            s.tempo = t->tempo;
            s.beats = static_cast<double> (t->song_pos_beats) / static_cast<double> (CLAP_BEATTIME_FACTOR);
            s.seconds = static_cast<double> (t->song_pos_seconds) / static_cast<double> (CLAP_SECTIME_FACTOR);
            s.barStart = static_cast<double> (t->bar_start) / static_cast<double> (CLAP_BEATTIME_FACTOR);
            s.bar = t->bar_number;
            s.num = t->tsig_num;
            s.denom = t->tsig_denom;
        }
        else
            s.flags = 0xffffffffu;

        const bool hasInput = proc->audio_inputs_count > 0 && proc->audio_inputs[0].channel_count >= 2;
        const bool hasKey = proc->audio_inputs_count > 1 && proc->audio_inputs[1].channel_count >= 2;
        for (uint32_t c = 0; c < 2; ++c)
            for (uint32_t i = 0; i < proc->frames_count; ++i)
                proc->audio_outputs[0].data32[c][i] = (hasInput ? proc->audio_inputs[0].data32[c][i] : 0.0f)
                                                    + (hasKey ? proc->audio_inputs[1].data32[c][i] : 0.0f);
        return CLAP_PROCESS_CONTINUE;
    }

    const void* getExtension (const clap_plugin_t*, const char* id)
    {
        if (std::strcmp (id, CLAP_EXT_STATE) == 0) return &state;
        if (std::strcmp (id, CLAP_EXT_AUDIO_PORTS) == 0) return &audioPorts;
        return nullptr;
    }
    void onMainThread (const clap_plugin_t*) {}

    // ---- MS Latency Synth (audit H5) ----
    constexpr std::uint32_t synthLatency = 480;

    struct Synth
    {
        clap_plugin_t plugin {};
        std::int64_t pos = 0, onAt = -1, offAt = -1;
    };

    Synth& synthSelf (const clap_plugin_t* p) { return *static_cast<Synth*> (p->plugin_data); }

    const char* const synthFeatures[] = { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, nullptr };
    const clap_plugin_descriptor_t synthDescriptor = {
        CLAP_VERSION_INIT, "com.musicstudio.test.latencysynth", "MS Latency Synth", "Music Studio Tests",
        "", "", "", "1.0.0", "Test fixture", synthFeatures
    };

    uint32_t synthPortsCount (const clap_plugin_t*, bool isInput) { return isInput ? 0 : 1; }
    bool synthPortsGet (const clap_plugin_t*, uint32_t index, bool isInput, clap_audio_port_info_t* info)
    {
        return ! isInput && portsGet (nullptr, index, false, info);
    }
    const clap_plugin_audio_ports_t synthAudioPorts = { synthPortsCount, synthPortsGet };

    uint32_t notePortsCount (const clap_plugin_t*, bool isInput) { return isInput ? 1 : 0; }
    bool notePortsGet (const clap_plugin_t*, uint32_t index, bool isInput, clap_note_port_info_t* info)
    {
        if (! isInput || index != 0)
            return false;
        info->id = 0;
        info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
        info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
        std::strncpy (info->name, "Notes", CLAP_NAME_SIZE);
        return true;
    }
    const clap_plugin_note_ports_t notePorts = { notePortsCount, notePortsGet };

    uint32_t latencyGet (const clap_plugin_t*) { return synthLatency; }
    const clap_plugin_latency_t latency = { latencyGet };

    void synthDestroy (const clap_plugin_t* p) { delete &synthSelf (p); }

    clap_process_status synthProcess (const clap_plugin_t* p, const clap_process_t* proc)
    {
        auto& s = synthSelf (p);
        const auto* in = proc->in_events;
        for (uint32_t e = 0, n = in->size (in); e < n; ++e)
        {
            const auto* h = in->get (in, e);
            if (h->space_id != CLAP_CORE_EVENT_SPACE_ID)
                continue;
            const auto at = s.pos + static_cast<std::int64_t> (h->time) + synthLatency;
            bool on = h->type == CLAP_EVENT_NOTE_ON, off = h->type == CLAP_EVENT_NOTE_OFF;
            if (h->type == CLAP_EVENT_MIDI)
            {
                const auto* m = reinterpret_cast<const clap_event_midi_t*> (h);
                const auto status = m->data[0] & 0xf0;
                on = status == 0x90 && m->data[2] > 0;
                off = status == 0x80 || (status == 0x90 && m->data[2] == 0);
            }
            if (on)
            {
                s.onAt = at;
                s.offAt = -1;
            }
            else if (off && s.onAt >= 0)
                s.offAt = at;
        }

        for (uint32_t i = 0; i < proc->frames_count; ++i)
        {
            const auto t = s.pos + static_cast<std::int64_t> (i);
            const bool sounding = s.onAt >= 0 && t >= s.onAt && (s.offAt < 0 || t < s.offAt);
            for (uint32_t c = 0; c < 2; ++c)
                proc->audio_outputs[0].data32[c][i] = sounding ? 0.25f : 0.0f;
        }
        s.pos += proc->frames_count;
        return CLAP_PROCESS_CONTINUE;
    }

    void synthReset (const clap_plugin_t* p)
    {
        auto& s = synthSelf (p);
        s.onAt = s.offAt = -1;
    }

    const void* synthExtension (const clap_plugin_t*, const char* id)
    {
        if (std::strcmp (id, CLAP_EXT_AUDIO_PORTS) == 0) return &synthAudioPorts;
        if (std::strcmp (id, CLAP_EXT_NOTE_PORTS) == 0) return &notePorts;
        if (std::strcmp (id, CLAP_EXT_LATENCY) == 0) return &latency;
        return nullptr;
    }

    uint32_t factoryCount (const clap_plugin_factory_t*) { return 2; }
    const clap_plugin_descriptor_t* factoryDescriptor (const clap_plugin_factory_t*, uint32_t index)
    {
        return index == 0 ? &descriptor : index == 1 ? &synthDescriptor : nullptr;
    }
    const clap_plugin_t* factoryCreate (const clap_plugin_factory_t*, const clap_host_t* host, const char* id)
    {
        if (! clap_version_is_compatible (host->clap_version))
            return nullptr;
        if (std::strcmp (id, synthDescriptor.id) == 0)
        {
            auto* s = new Synth();
            s->plugin = { &synthDescriptor, s, init, synthDestroy, activate, deactivate, startProcessing, stopProcessing,
                          synthReset, synthProcess, synthExtension, onMainThread };
            return &s->plugin;
        }
        if (std::strcmp (id, descriptor.id) != 0)
            return nullptr;
        auto* s = new Probe();
        s->plugin = { &descriptor, s, init, destroy, activate, deactivate, startProcessing, stopProcessing,
                      reset, process, getExtension, onMainThread };
        return &s->plugin;
    }
    const clap_plugin_factory_t factory = { factoryCount, factoryDescriptor, factoryCreate };

    bool entryInit (const char*) { return true; }
    void entryDeinit() {}
    const void* entryGetFactory (const char* id) { return std::strcmp (id, CLAP_PLUGIN_FACTORY_ID) == 0 ? &factory : nullptr; }
}

const clap_plugin_entry_t clap_entry = { CLAP_VERSION_INIT, entryInit, entryDeinit, entryGetFactory };
