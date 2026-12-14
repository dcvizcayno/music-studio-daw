// Minimal CLAP instrument used only by the host tests. Not shipped.
// Monophonic sine: note on -> 0.5 amplitude sine at the note's frequency, note off -> silence.
// Accepts CLAP note events and raw MIDI. One stereo output port, one note input port.
// State (clap.state): 4 magic bytes "MSv1" then the note level as a float (default 0.5).
// Parameters (clap.params): one automatable "Gain" (id 7, 0 to 2, default 1) on the output.
// The same file also holds "MS Test Gain" (an audio effect, plugin index 1): stereo in, stereo
// out, the input times Gain, no note port. It lets tests check that mixer slots pick the effect.

#include <clap/clap.h>

#include <cmath>
#include <cstring>

namespace
{
    constexpr double twoPi = 6.283185307179586;

    struct Synth
    {
        clap_plugin_t plugin {};
        const clap_host_t* host = nullptr;
        double sampleRate = 48000.0;
        double phase = 0.0;
        double frequency = 0.0;
        int activeKey = -1;
        int activeChannel = -1;
        float amplitude = 0.0f;
        float level = 0.5f;
        double gain = 1.0;
        bool effect = false;   ///< the "MS Test Gain" effect rather than the sine
    };

    constexpr clap_id gainParamId = 7;

    const char* const features[] = { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, nullptr };

    const clap_plugin_descriptor_t descriptor = {
        CLAP_VERSION_INIT,
        "com.musicstudio.test.sine",
        "MS Test Sine",
        "Music Studio Tests",
        "", "", "",
        "1.0.0",
        "Test fixture",
        features
    };

    const char* const effectFeatures[] = { CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_UTILITY, nullptr };

    const clap_plugin_descriptor_t effectDescriptor = {
        CLAP_VERSION_INIT,
        "com.musicstudio.test.gain",
        "MS Test Gain",
        "Music Studio Tests",
        "", "", "",
        "1.0.0",
        "Test fixture",
        effectFeatures
    };

    Synth& self (const clap_plugin_t* p) { return *static_cast<Synth*> (p->plugin_data); }

    void noteOn (Synth& s, int key, int channel)
    {
        s.activeKey = key;
        s.activeChannel = channel;
        s.frequency = 440.0 * std::pow (2.0, (key - 69) / 12.0);
        s.amplitude = s.level;
    }

    /** Like a real multitimbral synth, a note-off only ends the note on its own MIDI channel. */
    void noteOff (Synth& s, int key, int channel)
    {
        if ((key == s.activeKey && (channel < 0 || channel == s.activeChannel)) || key < 0)
        {
            s.activeKey = -1;
            s.amplitude = 0.0f;
        }
    }

    void handleEvent (Synth& s, const clap_event_header_t* e)
    {
        if (e->space_id != CLAP_CORE_EVENT_SPACE_ID)
            return;

        if (e->type == CLAP_EVENT_PARAM_VALUE)
        {
            const auto* pv = reinterpret_cast<const clap_event_param_value_t*> (e);
            if (pv->param_id == gainParamId)
                s.gain = pv->value < 0.0 ? 0.0 : pv->value > 2.0 ? 2.0 : pv->value;
        }
        else if (e->type == CLAP_EVENT_NOTE_ON)
            noteOn (s, reinterpret_cast<const clap_event_note_t*> (e)->key, reinterpret_cast<const clap_event_note_t*> (e)->channel);
        else if (e->type == CLAP_EVENT_NOTE_OFF)
            noteOff (s, reinterpret_cast<const clap_event_note_t*> (e)->key, reinterpret_cast<const clap_event_note_t*> (e)->channel);
        else if (e->type == CLAP_EVENT_NOTE_EXPRESSION)
        {
            // Tuning (semitones) retunes the sounding note, so tests can hear note expressions arrive.
            const auto* x = reinterpret_cast<const clap_event_note_expression_t*> (e);
            if (x->expression_id == CLAP_NOTE_EXPRESSION_TUNING && x->key == s.activeKey)
                s.frequency = 440.0 * std::pow (2.0, (x->key - 69 + x->value) / 12.0);
        }
        else if (e->type == CLAP_EVENT_MIDI)
        {
            const auto* m = reinterpret_cast<const clap_event_midi_t*> (e);
            const int status = m->data[0] & 0xf0;
            if (status == 0x90 && m->data[2] > 0) noteOn (s, m->data[1], m->data[0] & 0x0f);
            else if (status == 0x80 || status == 0x90) noteOff (s, m->data[1], m->data[0] & 0x0f);
        }
    }

    // Extensions -------------------------------------------------------------------
    uint32_t audioPortsCount (const clap_plugin_t* p, bool isInput) { return isInput ? (self (p).effect ? 1 : 0) : 1; }
    bool audioPortsGet (const clap_plugin_t* p, uint32_t index, bool isInput, clap_audio_port_info_t* info)
    {
        if ((isInput && ! self (p).effect) || index != 0)
            return false;
        info->id = 0;
        std::strncpy (info->name, isInput ? "In" : "Out", CLAP_NAME_SIZE);
        info->flags = CLAP_AUDIO_PORT_IS_MAIN;
        info->channel_count = 2;
        info->port_type = CLAP_PORT_STEREO;
        info->in_place_pair = CLAP_INVALID_ID;
        return true;
    }
    const clap_plugin_audio_ports_t audioPorts = { audioPortsCount, audioPortsGet };

    uint32_t notePortsCount (const clap_plugin_t* p, bool isInput) { return isInput && ! self (p).effect ? 1 : 0; }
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

    uint32_t paramsCount (const clap_plugin_t*) { return 1; }
    bool paramsInfo (const clap_plugin_t*, uint32_t index, clap_param_info_t* info)
    {
        if (index != 0)
            return false;
        *info = {};
        info->id = gainParamId;
        info->flags = CLAP_PARAM_IS_AUTOMATABLE;
        std::strncpy (info->name, "Gain", CLAP_NAME_SIZE);
        info->min_value = 0.0;
        info->max_value = 2.0;
        info->default_value = 1.0;
        return true;
    }
    bool paramsValue (const clap_plugin_t* p, clap_id id, double* value)
    {
        if (id != gainParamId)
            return false;
        *value = self (p).gain;
        return true;
    }
    bool paramsValueToText (const clap_plugin_t*, clap_id, double, char*, uint32_t) { return false; }
    bool paramsTextToValue (const clap_plugin_t*, clap_id, const char*, double*) { return false; }
    void paramsFlush (const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t*)
    {
        for (uint32_t i = 0; i < in->size (in); ++i)
            handleEvent (self (p), in->get (in, i));
    }
    const clap_plugin_params_t params = { paramsCount, paramsInfo, paramsValue, paramsValueToText, paramsTextToValue, paramsFlush };

    // Plugin -----------------------------------------------------------------------
    bool init (const clap_plugin_t*) { return true; }
    void destroy (const clap_plugin_t* p) { delete &self (p); }
    bool activate (const clap_plugin_t* p, double sr, uint32_t, uint32_t) { self (p).sampleRate = sr; return true; }
    void deactivate (const clap_plugin_t*) {}
    bool startProcessing (const clap_plugin_t*) { return true; }
    void stopProcessing (const clap_plugin_t*) {}
    void reset (const clap_plugin_t* p) { self (p).amplitude = 0.0f; self (p).phase = 0.0; }

    clap_process_status process (const clap_plugin_t* p, const clap_process_t* proc)
    {
        auto& s = self (p);
        const auto numEvents = proc->in_events->size (proc->in_events);
        uint32_t nextEvent = 0;

        for (uint32_t i = 0; i < proc->frames_count; ++i)
        {
            while (nextEvent < numEvents)
            {
                const auto* e = proc->in_events->get (proc->in_events, nextEvent);
                if (e->time > i)
                    break;
                handleEvent (s, e);
                ++nextEvent;
            }

            if (s.effect)
            {
                const auto gain = static_cast<float> (s.gain);
                const bool hasInput = proc->audio_inputs_count > 0 && proc->audio_inputs[0].channel_count >= 2;
                for (uint32_t c = 0; c < 2; ++c)
                    proc->audio_outputs[0].data32[c][i] = hasInput ? proc->audio_inputs[0].data32[c][i] * gain : 0.0f;
                continue;
            }

            float value = 0.0f;
            if (s.amplitude > 0.0f)
            {
                value = s.amplitude * static_cast<float> (s.gain * std::sin (s.phase));
                s.phase += twoPi * s.frequency / s.sampleRate;
                if (s.phase > twoPi)
                    s.phase -= twoPi;
            }

            proc->audio_outputs[0].data32[0][i] = value;
            proc->audio_outputs[0].data32[1][i] = value;
        }

        return CLAP_PROCESS_CONTINUE;
    }

    // State ------------------------------------------------------------------------
    bool stateSave (const clap_plugin_t* p, const clap_ostream_t* stream)
    {
        unsigned char bytes[8] = { 'M', 'S', 'v', '1' };
        std::memcpy (bytes + 4, &self (p).level, 4);
        return stream->write (stream, bytes, sizeof (bytes)) == static_cast<int64_t> (sizeof (bytes));
    }
    bool stateLoad (const clap_plugin_t* p, const clap_istream_t* stream)
    {
        unsigned char bytes[8] {};
        int64_t got = 0;
        while (got < 8)
        {
            const auto n = stream->read (stream, bytes + got, static_cast<uint64_t> (8 - got));
            if (n <= 0)
                return false;
            got += n;
        }
        if (std::memcmp (bytes, "MSv1", 4) != 0)
            return false;
        float level = 0.0f;
        std::memcpy (&level, bytes + 4, 4);
        if (! (level >= 0.0f && level <= 1.0f))
            return false;
        self (p).level = level;
        return true;
    }
    const clap_plugin_state_t state = { stateSave, stateLoad };

    const void* getExtension (const clap_plugin_t*, const char* id)
    {
        if (std::strcmp (id, CLAP_EXT_STATE) == 0) return &state;
        if (std::strcmp (id, CLAP_EXT_AUDIO_PORTS) == 0) return &audioPorts;
        if (std::strcmp (id, CLAP_EXT_NOTE_PORTS) == 0) return &notePorts;
        if (std::strcmp (id, CLAP_EXT_PARAMS) == 0) return &params;
        return nullptr;
    }

    void onMainThread (const clap_plugin_t*) {}

    // Factory and entry ------------------------------------------------------------
    uint32_t factoryCount (const clap_plugin_factory_t*) { return 2; }
    const clap_plugin_descriptor_t* factoryDescriptor (const clap_plugin_factory_t*, uint32_t index)
    {
        return index == 0 ? &descriptor : index == 1 ? &effectDescriptor : nullptr;
    }
    const clap_plugin_t* factoryCreate (const clap_plugin_factory_t*, const clap_host_t* host, const char* id)
    {
        if (! clap_version_is_compatible (host->clap_version))
            return nullptr;
        const bool effect = std::strcmp (id, effectDescriptor.id) == 0;
        if (! effect && std::strcmp (id, descriptor.id) != 0)
            return nullptr;

        auto* s = new Synth();
        s->host = host;
        s->effect = effect;
        s->plugin = { effect ? &effectDescriptor : &descriptor, s, init, destroy, activate, deactivate, startProcessing, stopProcessing,
                      reset, process, getExtension, onMainThread };
        return &s->plugin;
    }
    const clap_plugin_factory_t factory = { factoryCount, factoryDescriptor, factoryCreate };

    bool entryInit (const char*) { return true; }
    void entryDeinit() {}
    const void* entryGetFactory (const char* id)
    {
        return std::strcmp (id, CLAP_PLUGIN_FACTORY_ID) == 0 ? &factory : nullptr;
    }
}

const clap_plugin_entry_t clap_entry = { CLAP_VERSION_INIT, entryInit, entryDeinit, entryGetFactory };
