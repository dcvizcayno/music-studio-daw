#pragma once

#include <ms/engine/HostedPlugin.h>

#include <clap/clap.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>

namespace ms::engine::transport
{
    /** The song position in CLAP's fixed-point form (CLAP_BEATTIME_FACTOR, CLAP_SECTIME_FACTOR). */
    inline clap_beattime toBeatTime (double beats) noexcept
    {
        return static_cast<clap_beattime> (std::llround (beats * static_cast<double> (CLAP_BEATTIME_FACTOR)));
    }
    inline clap_sectime toSecTime (double seconds) noexcept
    {
        return static_cast<clap_sectime> (std::llround (seconds * static_cast<double> (CLAP_SECTIME_FACTOR)));
    }

    /** The transport a CLAP plugin reads from clap_process_t::transport. */
    inline clap_event_transport_t toClap (const HostTransport& t) noexcept
    {
        clap_event_transport_t e {};
        e.header.size = sizeof (e);
        e.header.time = 0;
        e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        e.header.type = CLAP_EVENT_TRANSPORT;
        e.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_SECONDS_TIMELINE
                  | CLAP_TRANSPORT_HAS_TIME_SIGNATURE;
        if (t.playing)   e.flags |= CLAP_TRANSPORT_IS_PLAYING;
        if (t.recording) e.flags |= CLAP_TRANSPORT_IS_RECORDING;
        if (t.looping)   e.flags |= CLAP_TRANSPORT_IS_LOOP_ACTIVE;
        if (t.playing && t.beat < 0.0) e.flags |= CLAP_TRANSPORT_IS_WITHIN_PRE_ROLL;
        e.song_pos_beats = toBeatTime (t.beat);
        e.song_pos_seconds = toSecTime (t.seconds);
        e.tempo = t.bpm;
        e.tempo_inc = 0.0;   // the player cuts blocks at tempo changes, so tempo holds for the block
        e.loop_start_beats = toBeatTime (t.loopStartBeat);
        e.loop_end_beats = toBeatTime (t.loopEndBeat);
        e.loop_start_seconds = toSecTime (t.loopStartSeconds);
        e.loop_end_seconds = toSecTime (t.loopEndSeconds);
        e.bar_start = toBeatTime (t.barStartBeat);
        e.bar_number = t.barNumber;
        e.tsig_num = static_cast<std::uint16_t> (std::clamp (t.timeSigNumerator, 1, 64));
        e.tsig_denom = static_cast<std::uint16_t> (std::clamp (t.timeSigDenominator, 1, 64));
        return e;
    }

    /** The position a VST3, AU or LV2 plugin reads from its AudioPlayHead. */
    inline juce::AudioPlayHead::PositionInfo toJuce (const HostTransport& t)
    {
        juce::AudioPlayHead::PositionInfo p;
        p.setBpm (t.bpm);
        p.setTimeSignature (juce::AudioPlayHead::TimeSignature { t.timeSigNumerator, t.timeSigDenominator });
        p.setPpqPosition (t.beat);
        p.setPpqPositionOfLastBarStart (t.barStartBeat);
        p.setBarCount (t.barNumber);
        p.setTimeInSeconds (t.seconds);
        p.setTimeInSamples (t.samples);
        p.setIsPlaying (t.playing);
        p.setIsRecording (t.recording);
        p.setIsLooping (t.looping);
        p.setLoopPoints (juce::AudioPlayHead::LoopPoints { t.loopStartBeat, t.loopEndBeat });
        return p;
    }
}
