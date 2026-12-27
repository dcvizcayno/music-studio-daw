// FL Studio playlist and recording workflows on the Studio (ADR-0072): Pattern-mode recording,
// the record filter, input quantize, cancel recording, the always-on score log, the typing
// keyboard in every view, several arrangements, consolidate and split by channel.
#include "Studio.h"
#include "Export.h"
#include "SetupSettings.h"
#include "views/AutomationUi.h"

#include <ms/model/Arrangements.h>
#include <ms/model/AutomationClips.h>
#include <ms/model/Editing.h>
#include <ms/model/Patterns.h>
#include <ms/model/Takes.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    namespace
    {
        juce::String text (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        /** Musical typing: the home row plays white keys from C, the row above the black keys
            (the same layout as the piano roll had, now in every view). */
        int typedSemitone (juce::juce_wchar c) noexcept
        {
            switch (juce::CharacterFunctions::toLowerCase (c))
            {
                case 'a': return 0;  case 'w': return 1;  case 's': return 2;  case 'e': return 3;
                case 'd': return 4;  case 'f': return 5;  case 't': return 6;  case 'g': return 7;
                case 'y': return 8;  case 'h': return 9;  case 'u': return 10; case 'j': return 11;
                case 'k': return 12; case 'o': return 13; case 'l': return 14; case 'p': return 15;
                case ';': return 16; case '\'': return 17;
                default: return -1;
            }
        }

        juce::String noteName (int key)
        {
            static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            return juce::String (names[key % 12]) + juce::String (key / 12 - 1);
        }
    }

    // ---- Recording options ---------------------------------------------------------------

    void Studio::setRecordFilter (RecordFilter f)
    {
        filter = f;
        setMessage ("Record filter: " + juce::String (f.audio && f.notes ? "audio and notes"
                                                      : f.audio ? "audio only" : f.notes ? "notes only" : "nothing (turn audio or notes on)"));
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::setInputQuantize (double gridBeats)
    {
        inputGrid = std::isfinite (gridBeats) ? std::clamp (gridBeats, 0.0, 4.0) : 0.0;
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::setPatternRunsOn (bool on)
    {
        if (patternRunsOnSetting == on)
            return;
        patternRunsOnSetting = on;
        setMessage (on ? "Pattern mode: recording keeps going until you stop, and the pattern grows"
                       : "Pattern mode: recording loops the pattern, and every pass adds notes");
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::followClipLength (model::Id clipId)
    {
        const auto* clip = song.findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::pattern)
            return;
        const auto id = clip->patternId;
        if (! model::patterns::followLength (song, id, clip->patternOffsetBeats + clip->lengthBeats))
            return;
        changed();
        const auto* p = song.findPattern (id);
        const auto bars = juce::String (p->lengthBeats() / song.beatsPerBar(), 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
        setMessage (text (p->name) + " is now " + bars + (bars == "1" ? " bar" : " bars") + " in the piano roll too (Ctrl+drag repeats it instead)");
    }

    void Studio::cancelRecording()
    {
        if (! isRecording())
        {
            setMessage ("Nothing is being recorded");
            return;
        }
        if (recordingAudio)
            audio.stopRecording();
        audio.projectPlayer().setMidiCapture (false);
        std::vector<engine::ProjectPlayer::CapturedMidi> discard;
        audio.projectPlayer().takeCapturedMidi (discard);
        if (recordingAudio)
            recordingFile.deleteFile();
        recordedMidi.clear();
        recordingTrack = recordingNoteTrack = model::invalidId;
        patternRecording = false;
        recordingPattern = model::invalidId;
        recordingAudio = false;
        live = {};
        audio.projectPlayer().stop();
        if (std::exchange (patternRunningOn, false))
        {
            pushToEngine();
            audio.projectPlayer().setPlayheadBeat (0.0);
        }
        setMessage ("Recording cancelled: nothing was kept");
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    // ---- MIDI keyboards (ADR-0220) -------------------------------------------------------

    void Studio::watchMidiInputs (juce::StringArray off)
    {
        midiInputsOff = std::move (off);
        auto& devices = audio.deviceManager();
        if (! midiWatch.isOpen)
            midiWatch.isOpen = [&devices] (const juce::String& id) { return devices.isMidiInputDeviceEnabled (id); };
        if (! midiWatch.open)
            midiWatch.open = [&devices] (const juce::String& id) { devices.setMidiInputDeviceEnabled (id, true); };
        watchingMidi = true;
        checkMidiInputs();
    }

    void Studio::checkMidiInputs()
    {
        if (! watchingMidi)
            return;
        lastMidiCheck = juce::Time::getMillisecondCounter();
        auto off = midiInputsOff;
        off.addArray (audio.midi1PortsReplaced());
        const auto change = midiWatch.check (availableMidiInputs(), off);
        if (! change.back.isEmpty())
            setMessage (change.back.joinIntoString (", ") + (change.back.size() == 1 ? " is" : " are") + " connected again and ready to record");
        if (! change.busy.isEmpty())
            setMessage (midiInputWarning());
        if (! change.back.isEmpty() || ! change.busy.isEmpty())
            listeners.call ([] (Listener& l) { l.selectionChanged(); });   // the piano roll shows the warning
    }

    void Studio::setMidiInputWanted (const juce::String& identifier, bool wanted)
    {
        if (wanted)
            midiInputsOff.removeString (identifier);
        else
        {
            midiInputsOff.addIfNotAlreadyThere (identifier);
            audio.deviceManager().setMidiInputDeviceEnabled (identifier, false);
        }
        checkMidiInputs();
        if (onAppSettingChanged)
            onAppSettingChanged();
    }

    juce::String Studio::midiInputWarning() const
    {
        const auto names = midiWatch.busyNames();
        if (names.isEmpty())
            return {};
        return names.joinIntoString (", ") + " cannot be opened: another program is probably using "
               + (names.size() == 1 ? "it. Close that program and it connects by itself"
                                    : "them. Close that program and they connect by themselves");
    }

    // ---- Recording into the pattern (Pattern mode) ---------------------------------------

    void Studio::startPatternRecording()
    {
        const auto* pattern = song.findPattern (patternSel);
        const auto* inst = song.findInstrument (instrumentSel);
        if (! filter.notes)
        {
            setMessage ("Pattern mode records notes, and notes are off in the record filter");
            return;
        }
        if (pattern == nullptr || inst == nullptr)
        {
            setMessage ("Select a pattern and an instrument to record into");
            return;
        }
        patternRecording = true;
        recordingPattern = pattern->id;
        recordingInstrument = inst->id;
        recordingAudio = false;
        recordedMidi.clear();
        live = {};
        const auto patternId = pattern->id;
        const auto name = text (pattern->name), player = text (inst->name);
        patternRunningOn = patternRunsOnSetting && ! model::patterns::hasSteps (*pattern);
        if (patternRunningOn)
        {
            // A clip stretched over a short pattern: write its bars out first, so new notes land once.
            double longest = 0.0;
            for (const auto& t : song.tracks)
                for (const auto& c : t.clips)
                    if (c.kind == model::ClipKind::pattern && c.patternId == patternId)
                        longest = std::max (longest, c.patternOffsetBeats + c.lengthBeats);
            const auto before = song;
            if (longest > pattern->lengthBeats() && model::patterns::followLength (song, patternId, longest))
            {
                checkpointFrom (before);
                changed();
            }
            else
                pushToEngine();
            if (playhead() >= song.findPattern (patternId)->lengthBeats())
                audio.projectPlayer().setPlayheadBeat (0.0);
        }
        audio.projectPlayer().resetLoopCount();
        audio.projectPlayer().setMidiCapture (true);
        recordMidiFrom = playhead();
        const auto countBeats = model::countInBeats (countInSetting, song.beatsPerBar());
        if (! isPlaying() && countBeats > 0.0)
            audio.projectPlayer().playWithCountIn (countBeats);
        else if (! isPlaying())
            audio.projectPlayer().play();
        setMessage ("Recording " + player + " into " + name + (patternRunningOn ? " until you stop..." : " (it loops; every pass adds notes)..."));
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::finishPatternRecording()
    {
        drainRecordedMidi();
        audio.projectPlayer().setMidiCapture (false);
        patternRecording = false;
        const auto patternId = recordingPattern;
        recordingPattern = model::invalidId;
        live = {};
        const bool ranOn = std::exchange (patternRunningOn, false);
        const auto endBeat = playhead();
        const juce::ScopeGuard backToLoop { [this, ranOn, patternId]
        {
            if (! ranOn)
                return;
            pushToEngine();
            if (const auto* p = song.findPattern (patternId); p != nullptr && playhead() >= p->lengthBeats())
                audio.projectPlayer().setPlayheadBeat (0.0);
        } };

        const auto* pattern = song.findPattern (patternId);
        if (pattern == nullptr || song.findInstrument (recordingInstrument) == nullptr || recordedMidi.empty())
        {
            recordedMidi.clear();
            setMessage (withMidiWarning ("Nothing was played, so the pattern is unchanged"));
            return;
        }

        // You play to what you hear, which is the output latency late; positions wrap at the pattern end.
        const auto length = pattern->lengthBeats();
        const auto status = audio.deviceStatus();
        const auto outBeats = status.sampleRate > 0.0 ? status.reportedOutputLatencySamples / status.sampleRate * song.bpm / 60.0 : 0.0;
        for (auto& e : recordedMidi)
        {
            if (ranOn)
            {
                e.beat = std::max (0.0, e.beat - outBeats);
                continue;
            }
            e.beat = std::fmod (e.beat - outBeats, length);
            if (e.beat < 0.0)
                e.beat += length;
        }
        if (ranOn)
            std::erase_if (recordedMidi, [] (const auto& e) { return e.pass > 0; });   // past the longest pattern there is
        auto notes = ranOn ? model::pairNotes (recordedMidi, std::max (0.0, endBeat - outBeats), 0.0)
                           : model::pairNotes (recordedMidi, length, length);
        recordedMidi.clear();
        model::quantizeRecorded (notes, inputGrid);
        if (notes.empty())
        {
            setMessage (withMidiWarning ("Nothing was played, so the pattern is unchanged"));
            return;
        }
        checkpoint();
        if (ranOn)
        {
            double lastStart = 0.0, lastEnd = 0.0;
            for (const auto& n : notes)
            {
                lastStart = std::max (lastStart, n.startBeat);
                lastEnd = std::max (lastEnd, n.startBeat + n.lengthBeats);
            }
            model::patterns::growForRecording (song, patternId, lastStart, lastEnd);
        }
        const auto added = model::recordIntoPattern (song, patternId, recordingInstrument, notes);
        changed();
        setMessage ("Recorded " + juce::String (added) + (added == 1 ? " note into " : " notes into ")
                    + text (song.findPattern (patternId)->name));
    }

    // ---- The score log -------------------------------------------------------------------

    void Studio::drainScoreLog()
    {
        std::vector<engine::ProjectPlayer::LoggedMidi> fresh;
        audio.projectPlayer().takeLoggedMidi (fresh);
        const auto rate = audio.projectPlayer().sampleRateInUse();
        if (rate <= 0.0)
            return;
        for (const auto& e : fresh)
            scoreLog.push_back ({ static_cast<double> (e.sample) / rate, e.instrument, e.data[0], e.data[1], e.data[2] });
        if (! scoreLog.empty())
        {
            const auto oldest = scoreLog.back().seconds - model::scoreLogSeconds;
            while (! scoreLog.empty() && scoreLog.front().seconds < oldest)
                scoreLog.pop_front();
        }
    }

    double Studio::scoreLogLength() const noexcept
    {
        return scoreLog.size() < 2 ? 0.0 : scoreLog.back().seconds - scoreLog.front().seconds;
    }

    void Studio::clearScoreLog()
    {
        scoreLog.clear();
        setMessage ("Score log cleared");
    }

    // ---- Audio logger (ADR-0084) -------------------------------------------------------------

    void Studio::applyAudioLogger()
    {
        auto& player = audio.projectPlayer();
        const auto rate = player.sampleRateInUse();
        if (loggerRate > 0.0 && rate != loggerRate)
            player.audioLog().clear();   // audio logged at the old rate would play at the wrong speed
        loggerRate = rate;
        player.setAudioLogBeforeEffects (loggerSettings.beforeEffects);
        player.audioLog().setCapacity (loggerSettings.on && rate > 0.0
                                           ? static_cast<std::int64_t> (std::llround (loggerSettings.minutes * 60.0 * rate))
                                           : std::int64_t { 0 });
    }

    void Studio::setAudioLogger (AudioLoggerSettings s)
    {
        s.minutes = setup::validLogMinutes (s.minutes);
        if (s == loggerSettings)
            return;
        if (s.beforeEffects != loggerSettings.beforeEffects)
            audio.projectPlayer().audioLog().clear();   // one take never mixes two capture points
        loggerSettings = s;
        applyAudioLogger();
        if (onAppSettingChanged)
            onAppSettingChanged();
        setMessage (s.on ? "Audio logger keeps the last " + juce::String (s.minutes) + (s.minutes == 1 ? " minute" : " minutes")
                               + (s.beforeEffects ? " (before the master effects)" : " (after the master effects)")
                         : juce::String ("Audio logger off"));
    }

    double Studio::audioLogSeconds() const noexcept
    {
        const auto rate = audio.projectPlayer().sampleRateInUse();
        return rate > 0.0 ? static_cast<double> (audio.projectPlayer().audioLog().held()) / rate : 0.0;
    }

    void Studio::clearAudioLog()
    {
        audio.projectPlayer().audioLog().clear();
        setMessage ("Audio log cleared");
    }

    core::Result Studio::saveAudioLog (double minutes, bool addTrack, const juce::File& target)
    {
        const auto rate = audio.projectPlayer().sampleRateInUse();
        if (rate <= 0.0)
            return core::Result::failure ("No audio device is running.");
        std::vector<float> left, right;
        const auto want = static_cast<std::int64_t> (std::llround (std::max (0.0, minutes) * 60.0 * rate));
        audio.projectPlayer().audioLog().copyLast (want, left, right);
        // About -80 dBFS: quieter edges are dropped; a quarter second of them is kept.
        const auto span = dsp::audibleSpan (left, right, 1.0e-4f, static_cast<std::int64_t> (rate * 0.25));
        if (span.last <= span.first)
        {
            setMessage ("Nothing audible in the audio log");
            return core::Result::failure ("Nothing audible was logged in that time.");
        }
        const auto frames = static_cast<int> (span.last - span.first);
        juce::AudioBuffer<float> buffer (2, frames);
        std::copy (left.begin() + span.first, left.begin() + span.last, buffer.getWritePointer (0));
        std::copy (right.begin() + span.first, right.begin() + span.last, buffer.getWritePointer (1));

        auto file = target;
        if (file == juce::File())
            file = recordingsFolder().getChildFile ("Audio log").getNonexistentChildFile (
                songTitle() + " audio log " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"), ".wav");
        if (const auto written = writeFloatWav (file, buffer, rate); written.failed())
        {
            setMessage ("Saving the audio log failed: " + text (written.message()));
            return written;
        }
        const auto seconds = frames / rate;
        if (! addTrack)
        {
            setMessage ("Saved " + juce::String (seconds, 1) + " s of the audio log to " + file.getFileName());
            return core::Result::success();
        }

        checkpoint();
        const auto at = std::max (0.0, playhead());
        const auto trackId = song.addTrack (("Audio log " + juce::Time::getCurrentTime().formatted ("%H:%M")).toStdString(), model::TrackKind::audio);
        song.findTrack (trackId)->mixerChannel = 0;   // plays to the master, like the audio it came from
        const auto path = file.getFullPathName().toStdString();
        const auto clipId = song.addAudioClip (trackId, path, at, std::max (0.25, song.beatsForSeconds (at, seconds)));
        changed();
        selectClip (clipId);
        setMessage ("Audio log: " + juce::String (seconds, 1) + " s on a new track at the playhead");
        return core::Result::success();
    }

    // ---- Retrospective physical-input history (P3-F01) ---------------------------------------

    namespace
    {
        int validInputHistorySeconds (int s) noexcept
        {
            constexpr int choices[] { 30, 60, 120, 300 };
            int best = 60;
            int bestDiff = 1000000;
            for (const int c : choices)
            {
                const int d = std::abs (s - c);
                if (d < bestDiff)
                {
                    bestDiff = d;
                    best = c;
                }
            }
            return best;
        }
    }

    void Studio::applyInputHistory()
    {
        const auto s = audio.deviceStatus();
        lastInputHistoryDeviceKey = juce::String (s.deviceName) + "|" + juce::String (s.sampleRate, 1)
                                    + "|" + juce::String (s.activeInputChannels);
        audio.engineProcessor().configureInputHistory (inputHistoryConfig.enabled,
                                                       inputHistoryConfig.firstInput,
                                                       inputHistoryConfig.numChannels,
                                                       static_cast<double> (inputHistoryConfig.seconds));
    }

    void Studio::pollInputHistory()
    {
        const auto s = audio.deviceStatus();
        const auto key = juce::String (s.deviceName) + "|" + juce::String (s.sampleRate, 1)
                         + "|" + juce::String (s.activeInputChannels);
        if (lastInputHistoryDeviceKey.isNotEmpty() && key != lastInputHistoryDeviceKey)
        {
            // Device replacement (different device/rate/input layout): clear volatile history
            // and never silently re-enable capture.
            audio.engineProcessor().clearInputHistory();
            applyInputHistory();
            listeners.call ([] (Listener& l) { l.transportChanged(); });
        }
        else if (lastInputHistoryDeviceKey.isEmpty())
        {
            lastInputHistoryDeviceKey = key;
        }
        audio.engineProcessor().inputHistory().drain();
    }

    void Studio::setInputHistorySettings (InputHistorySettings s)
    {
        s.seconds = validInputHistorySeconds (s.seconds);
        s.firstInput = std::max (0, s.firstInput);
        s.numChannels = std::clamp (s.numChannels, 1, 2);
        if (s == inputHistoryConfig)
            return;

        const bool turnedOff = inputHistoryConfig.enabled && ! s.enabled;
        inputHistoryConfig = s;
        if (turnedOff)
            audio.engineProcessor().clearInputHistory();
        applyInputHistory();
        if (onAppSettingChanged)
            onAppSettingChanged();
        listeners.call ([] (Listener& l) { l.transportChanged(); });

        if (! s.enabled)
            setMessage ("Retrospective input history off (volatile history cleared)");
        else if (isInputHistoryCapturing())
            setMessage ("Retrospective input history on: " + inputHistorySourceLabel() + " (" + juce::String (s.seconds) + " s)");
        else
            setMessage ("Retrospective input history enabled — waiting for an active audio input");
    }

    bool Studio::isInputHistoryCapturing() const noexcept
    {
        return inputHistoryConfig.enabled && audio.engineProcessor().inputHistory().isEnabled();
    }

    double Studio::inputHistorySeconds() const noexcept
    {
        return audio.engineProcessor().inputHistory().heldSeconds();
    }

    std::uint64_t Studio::inputHistoryMemoryBytes() const noexcept
    {
        const auto& log = audio.engineProcessor().inputHistory();
        if (log.isEnabled())
            return log.memoryBytes();
        if (! inputHistoryConfig.enabled)
            return 0;
        const auto rate = audio.deviceStatus().sampleRate > 0.0 ? audio.deviceStatus().sampleRate : 48000.0;
        return dsp::InputHistoryLog::estimatedMemoryBytes (rate, inputHistoryConfig.numChannels,
                                                           static_cast<double> (inputHistoryConfig.seconds));
    }

    bool Studio::inputHistoryHasGaps() const noexcept
    {
        return audio.engineProcessor().inputHistory().hasPendingGaps();
    }

    juce::String Studio::inputHistorySourceLabel() const
    {
        const auto names = inputNames();
        const int first = inputHistoryConfig.firstInput;
        const bool stereo = inputHistoryConfig.numChannels >= 2;
        if (first >= 0 && first < static_cast<int> (names.size()))
        {
            const auto n0 = juce::String::fromUTF8 (names[static_cast<size_t> (first)].c_str());
            if (stereo && first + 1 < static_cast<int> (names.size()))
                return n0 + " / " + juce::String::fromUTF8 (names[static_cast<size_t> (first + 1)].c_str()) + " (Stereo)";
            return n0 + " (Mono)";
        }
        if (stereo)
            return "Inputs " + juce::String (first + 1) + "-" + juce::String (first + 2) + " (Stereo)";
        return "Input " + juce::String (first + 1) + " (Mono)";
    }

    void Studio::clearInputHistory()
    {
        audio.engineProcessor().clearInputHistory();
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    dsp::InputHistorySnapshot Studio::snapshotInputHistory()
    {
        return audio.engineProcessor().inputHistory().snapshot();
    }

    Studio::RetrospectiveRecoveryResult Studio::recoverInputHistoryRange (const dsp::InputHistorySnapshot& snapshot,
                                                                          std::int64_t startFrame,
                                                                          std::int64_t endFrame,
                                                                          RetrospectivePlacement placement,
                                                                          model::Id targetTrackId,
                                                                          const juce::File& targetFile)
    {
        RetrospectiveRecoveryResult out;
        const auto extracted = snapshot.extractRange (startFrame, endFrame);
        if (! extracted.valid)
        {
            out.result = core::Result::failure (extracted.placementReason.empty()
                                                    ? "Could not extract the selected retrospective range."
                                                    : extracted.placementReason);
            return out;
        }
        if (snapshot.sampleRate <= 0.0 || extracted.numFrames <= 0)
        {
            out.result = core::Result::failure ("No valid sample rate or audio frames in selection.");
            return out;
        }

        const int ch = std::clamp (extracted.numChannels, 1, 2);
        const int frames = static_cast<int> (extracted.numFrames);
        juce::AudioBuffer<float> buffer (ch, frames);
        std::copy (extracted.left.begin(), extracted.left.end(), buffer.getWritePointer (0));
        if (ch >= 2 && extracted.right.size() == extracted.left.size())
            std::copy (extracted.right.begin(), extracted.right.end(), buffer.getWritePointer (1));

        auto file = targetFile;
        if (file == juce::File())
            file = recordingsFolder().getChildFile ("Retrospective").getNonexistentChildFile (
                songTitle() + " recovered " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"), ".wav");

        if (const auto written = writeFloatWav (file, buffer, snapshot.sampleRate); written.failed())
        {
            out.result = written;
            setMessage ("Could not save recovered take: " + text (written.message()));
            return out;
        }

        const bool useOriginal = (placement == RetrospectivePlacement::originalIfAvailable)
                                 && extracted.unambiguousOriginalPlacement;
        double startBeat = std::max (0.0, playhead());
        double fileOffsetSeconds = 0.0;
        double clipDurationSeconds = extracted.durationSeconds;

        if (useOriginal)
        {
            // Apply latency compensation ONCE using the same path as live recording.
            const auto placed = model::placeRecordedAudio (song, std::max (0.0, extracted.originalStartBeat),
                                                           recordLatencySeconds());
            startBeat = placed.startBeat;
            fileOffsetSeconds = placed.fileOffsetSeconds;
            clipDurationSeconds = std::max (0.05, extracted.durationSeconds - fileOffsetSeconds);
        }

        const double lengthBeats = std::max (0.25, song.beatsForSeconds (startBeat, clipDurationSeconds));
        const double endBeat = startBeat + lengthBeats;

        const auto before = song;
        model::Id trackId = model::invalidId;
        if (auto* explicitTrack = song.findTrack (targetTrackId); explicitTrack != nullptr && explicitTrack->kind == model::TrackKind::audio)
            trackId = explicitTrack->id;
        else if (auto* selTrack = song.findTrack (trackSel); selTrack != nullptr && selTrack->kind == model::TrackKind::audio)
            trackId = selTrack->id;
        else
            trackId = song.addTrack ("Recovered input", model::TrackKind::audio);

        model::Take take;
        take.id = song.newId();
        int takeNum = 1;
        if (const auto* t = song.findTrack (trackId))
            for (const auto& g : t->takeGroups)
                takeNum = std::max (takeNum, static_cast<int> (g.takes.size()) + 1);
        take.name = "Recovered " + std::to_string (takeNum);

        model::Clip clip;
        clip.id = song.newId();
        clip.kind = model::ClipKind::audio;
        clip.startBeat = startBeat;
        clip.lengthBeats = lengthBeats;
        clip.audioFile = file.getFullPathName().toStdString();
        clip.audioOffsetSeconds = fileOffsetSeconds;
        take.clips.push_back (std::move (clip));

        const auto added = model::addTakePreservingComp (song, trackId, startBeat, endBeat, std::move (take));
        if (added.groupId == model::invalidId)
        {
            song = before;
            out.result = core::Result::failure ("Could not create a take from the recovered audio.");
            return out;
        }

        checkpointFrom (before);
        selectTrack (trackId);
        out.result = core::Result::success();
        out.trackId = trackId;
        out.groupId = added.groupId;
        out.takeId = added.takeId;
        out.file = file;
        out.startBeat = startBeat;
        out.usedOriginalPlacement = useOriginal;
        setMessage ("Recovered " + juce::String (clipDurationSeconds, 1) + " s as a new take"
                    + (useOriginal ? " at original position" : " at playhead"));
        return out;
    }

    int Studio::dumpScoreLog (double minutes)
    {
        drainScoreLog();
        const auto* pattern = song.findPattern (patternSel);
        if (pattern == nullptr)
        {
            setMessage ("Select a pattern to dump the score log into");
            return 0;
        }
        const auto rate = audio.projectPlayer().sampleRateInUse();
        const auto now = rate > 0.0 ? static_cast<double> (audio.projectPlayer().samplesProcessed()) / rate
                                    : (scoreLog.empty() ? 0.0 : scoreLog.back().seconds);
        const std::vector<model::ScoreEvent> events (scoreLog.begin(), scoreLog.end());
        const auto notes = model::scoreLogNotes (events, now - std::clamp (minutes, 1.0, 30.0) * 60.0, now, song.tempoAt (0.0));
        if (notes.empty())
        {
            setMessage ("The score log has no notes from the last " + juce::String (minutes, 0) + " minutes");
            return 0;
        }
        checkpoint();
        const auto added = model::dumpScoreLog (song, pattern->id, notes);
        changed();
        setMessage ("Score log: " + juce::String (added) + " notes from the last " + juce::String (minutes, 0)
                    + " minutes are in " + text (song.findPattern (patternSel)->name));
        return added;
    }

    // ---- The typing keyboard -------------------------------------------------------------

    void Studio::setTypingKeyboard (bool on)
    {
        if (! on)
            releaseTypedKeys();
        typing = on;
        setMessage (on ? "Typing keyboard on: A plays " + noteName (typingBase) + ", Z and X change octave, in every view. "
                         "Letter shortcuts wait until it is off (Ctrl+T)"
                       : juce::String ("Typing keyboard off"));
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    bool Studio::typingKey (const juce::KeyPress& key)
    {
        if (! typing || key.getModifiers().isAnyModifierKeyDown())
            return false;
        const auto c = juce::CharacterFunctions::toLowerCase (key.getTextCharacter());
        if (c == 'z' || c == 'x')
        {
            releaseTypedKeys();
            typingBase = juce::jlimit (0, 108, typingBase + (c == 'x' ? 12 : -12));
            setMessage ("Typing keyboard: A plays " + noteName (typingBase));
            return true;
        }
        const auto semi = typedSemitone (c);
        if (semi < 0)
            return false;
        const auto code = key.getKeyCode();
        if (typedKeys.count (code) > 0)
            return true;   // key repeat
        const auto midiKey = typingBase + semi;
        if (midiKey > 127)
            return true;
        typedKeys[code] = midiKey;
        audio.queueMidi (juce::MidiMessage::noteOn (1, midiKey, static_cast<juce::uint8> (100)));
        return true;
    }

    bool Studio::liftTypedKeys()
    {
        // Also polled by the timer, so a key let go in any view (or after focus moved) stops its note.
        bool any = false;
        for (auto it = typedKeys.begin(); it != typedKeys.end();)
        {
            if (! juce::KeyPress::isKeyCurrentlyDown (it->first))
            {
                audio.queueMidi (juce::MidiMessage::noteOff (1, it->second));
                it = typedKeys.erase (it);
                any = true;
            }
            else
            {
                ++it;
            }
        }
        return any;
    }

    void Studio::releaseTypedKeys()
    {
        for (const auto& [code, midiKey] : typedKeys)
            audio.queueMidi (juce::MidiMessage::noteOff (1, midiKey));
        typedKeys.clear();
    }

    // ---- Arrangements --------------------------------------------------------------------

    bool Studio::switchArrangement (int index)
    {
        if (index < 0 || index >= model::arrangements::count (song) || index == song.arrangementIndex)
            return false;
        if (isRecording())
        {
            setMessage ("Finish recording before switching arrangements");
            return false;
        }
        checkpoint();
        model::arrangements::switchTo (song, index);
        changed();
        validateSelection();
        clipSel = model::invalidId;
        listeners.call ([] (Listener& l) { l.selectionChanged(); });
        setMessage ("Arrangement: " + text (song.arrangementName));
        return true;
    }

    int Studio::addArrangement (const std::string& name, bool clone)
    {
        if (isRecording())
        {
            setMessage ("Finish recording before adding an arrangement");
            return -1;
        }
        auto before = song;
        const auto index = model::arrangements::add (song, name, clone);
        if (index < 0)
        {
            setMessage ("A song holds at most " + juce::String (static_cast<int> (model::Project::maxArrangements)) + " arrangements");
            return -1;
        }
        checkpointFrom (std::move (before));
        changed();
        validateSelection();
        clipSel = model::invalidId;
        listeners.call ([] (Listener& l) { l.selectionChanged(); });
        setMessage ((clone ? "Cloned as " : "New arrangement: ") + text (song.arrangementName));
        return index;
    }

    bool Studio::renameArrangement (int index, const std::string& name)
    {
        auto before = song;
        if (! model::arrangements::rename (song, index, name))
            return false;
        checkpointFrom (std::move (before));
        changed();
        return true;
    }

    bool Studio::removeArrangement (int index)
    {
        if (isRecording())
            return false;
        const auto names = model::arrangements::names (song);
        auto before = song;
        if (! model::arrangements::remove (song, index))
        {
            setMessage ("A song keeps at least one arrangement");
            return false;
        }
        checkpointFrom (std::move (before));
        changed();
        validateSelection();
        clipSel = model::invalidId;
        listeners.call ([] (Listener& l) { l.selectionChanged(); });
        setMessage ("Removed " + text (names[static_cast<size_t> (index)]) + " (Undo brings it back)");
        return true;
    }

    bool Studio::mergeArrangement (int source, bool atPlayhead, bool atEnd, int mode)
    {
        if (isRecording())
        {
            setMessage ("Finish recording before merging arrangements");
            return false;
        }
        const auto names = model::arrangements::names (song);
        if (source < 0 || source >= static_cast<int> (names.size()))
            return false;
        model::arrangements::MergeOptions o;
        o.source = source;
        o.at = atEnd ? model::arrangements::MergeAt::end
                     : (atPlayhead ? model::arrangements::MergeAt::playhead : model::arrangements::MergeAt::start);
        o.mode = static_cast<model::arrangements::MergeMode> (std::clamp (mode, 0, 2));
        o.playheadBeat = playhead();
        auto before = song;
        const auto r = model::arrangements::merge (song, o);
        if (! r.merged)
        {
            setMessage (text (names[static_cast<size_t> (source)]) + " has no clips to merge");
            return false;
        }
        checkpointFrom (std::move (before));
        changed();
        validateSelection();
        auto bar = [this] (double beat) { return juce::String (static_cast<int> (std::floor (beat / song.beatsPerBar() + 1.0e-9)) + 1); };
        auto msg = "Merged " + text (names[static_cast<size_t> (source)]) + ": " + juce::String (r.clips) + " clips, bars "
                   + bar (r.fromBeat) + " to " + juce::String (static_cast<int> (std::round (r.toBeat / song.beatsPerBar())));
        if (r.newTracks > 0)
            msg << ", " << r.newTracks << (r.newTracks == 1 ? " new track" : " new tracks");
        setMessage (msg);
        return true;
    }

    // ---- Automation clips (ADR-0085) ---------------------------------------------------------

    model::Id Studio::addAutomationClip (model::AutomationTarget target, int channel, model::Id effectId, const std::string& param,
                                         const std::string& label, int sendTarget)
    {
        model::AutomationLane control;
        control.target = target;
        control.channel = channel;
        control.effectId = effectId;
        control.param = param;
        control.label = label;
        control.sendTarget = sendTarget;
        if (! automation::isPlayable (song, control))
            return model::invalidId;
        if (song.automationClips.size() >= model::Project::maxAutomationClips)
        {
            setMessage ("A song holds at most " + juce::String (static_cast<int> (model::Project::maxAutomationClips)) + " automation curves");
            return model::invalidId;
        }
        auto before = song;
        const auto bar = song.beatsPerBar();
        // As long as the song from the playhead's bar, at least one bar (ADR-0222).
        const auto at = std::floor (std::max (0.0, playhead()) / bar + 1.0e-9) * bar;
        const auto length = std::max (bar, model::laneSpan (song, control).to - at);
        const auto value = automation::currentControlValue (song, control);
        const auto name = automation::name (song, control).replace ("  ", " ").toStdString();
        const auto curve = model::autoclips::create (song, control, name, length,
                                                     { { 0.0, value, 0.0f }, { length, value, 0.0f } }, value);
        const auto track = model::autoclips::trackNamed (song, "Automation");
        const auto clip = model::autoclips::place (song, track, curve, at);
        if (clip == model::invalidId)
        {
            song.automationClips.erase (std::remove_if (song.automationClips.begin(), song.automationClips.end(),
                                                        [curve] (const model::AutomationClip& a) { return a.id == curve; }),
                                        song.automationClips.end());
            changed();
            return model::invalidId;
        }
        checkpointFrom (std::move (before));
        changed();
        selectClip (clip);
        setMessage ("Automation clip for " + text (name) + ": double-click it to draw the curve");
        return clip;
    }

    model::Id Studio::convertLaneToClip (model::Id laneId)
    {
        const auto* lane = song.findLane (laneId);
        if (lane == nullptr)
            return model::invalidId;
        if (lane->points.empty())
        {
            setMessage ("The lane has no points to move into a clip");
            return model::invalidId;
        }
        auto before = song;
        const auto name = automation::name (song, *lane).replace ("  ", " ").toStdString();
        const auto track = model::autoclips::trackNamed (song, "Automation");
        const auto clip = model::autoclips::fromLane (song, laneId, track, name);
        if (clip == model::invalidId)
            return model::invalidId;   // fromLane changes nothing when it fails
        checkpointFrom (std::move (before));
        changed();
        validateSelection();
        selectClip (clip);
        setMessage ("Moved the lane into an automation clip on the Automation track");
        return clip;
    }

    model::Id Studio::makeAutomationClipUnique (model::Id clipId)
    {
        auto before = song;
        const auto curve = model::autoclips::makeUnique (song, clipId);
        if (curve == model::invalidId)
            return model::invalidId;
        checkpointFrom (std::move (before));
        changed();
        if (const auto* c = song.findAutomationClip (curve))
            setMessage ("This clip now plays its own curve, " + text (c->name));
        return curve;
    }

    // ---- Consolidate and split by channel ------------------------------------------------

    core::Result Studio::consolidate (const std::vector<model::Id>& clipIds, bool fromSongStart)
    {
        std::vector<model::Id> clips;
        model::Id topTrack = model::invalidId;
        int topIndex = static_cast<int> (song.tracks.size());
        for (const auto id : model::arrangements::withGroups (song, clipIds))
        {
            model::Track* owner = nullptr;
            if (const auto* c = song.findClip (id, &owner); c != nullptr && c->takeGroup == model::invalidId)
            {
                clips.push_back (id);
                if (const auto index = song.trackIndex (owner->id); index < topIndex)
                {
                    topIndex = index;
                    topTrack = owner->id;
                }
            }
        }
        if (clips.empty())
        {
            setMessage ("Select clips to consolidate");
            return core::Result::failure ("No clips are selected.");
        }

        const auto span = model::arrangements::span (song, clips);
        const auto from = fromSongStart ? 0.0 : span.fromBeat;
        syncPluginStates();
        const auto status = audio.deviceStatus();
        const auto folder = recordingsFolder().getChildFile ("Consolidated");
        if (! folder.createDirectory())
            return core::Result::failure ("Cannot create " + folder.getFullPathName().toStdString());
        const auto file = folder.getNonexistentChildFile (songTitle() + " consolidated "
                                                          + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"), ".wav");

        ExportOptions o;
        o.sampleRate = status.isOpen && status.sampleRate > 0.0 ? status.sampleRate : 48000.0;
        o.fromBeat = from;
        o.toBeat = span.toBeat;
        o.tailSeconds = 2.0;
        o.dither = false;
        o.bitDepth = 32;
        o.masterEffects = false;   // the clip plays into the master, so its effects are not printed twice

        juce::MouseCursor::showWaitCursor();
        const auto rendered = exportSong (model::arrangements::onlyClips (song, clips), file, o);
        juce::MouseCursor::hideWaitCursor();
        if (rendered.result.failed())
        {
            setMessage ("Consolidate failed: " + text (rendered.result.message()));
            return rendered.result;
        }

        checkpoint();
        const auto path = file.getFullPathName().toStdString();
        const auto asset = audio.projectPlayer().loadAudio (path);
        const auto seconds = asset != nullptr ? asset->lengthSeconds() : song.secondsBetween (from, span.toBeat);
        const auto trackId = song.addTrack (file.getFileNameWithoutExtension().toStdString(), model::TrackKind::audio);
        auto* t = song.findTrack (trackId);
        t->mixerChannel = 0;   // FL routes a consolidated clip to the master
        if (const auto* top = song.findTrack (topTrack))
        {
            t->colour = top->colour;
            t->folder = top->folder;
            t->name = top->name + " (consolidated)";
        }
        song.moveTrackBlock (trackId, std::max (0, topIndex));
        const auto clipId = song.addAudioClip (trackId, path, from, std::max (0.25, song.beatsForSeconds (from, seconds)));
        for (const auto id : clips)
            if (auto* c = song.findClip (id))
                c->muted = true;
        changed();
        selectClip (clipId);
        setMessage ("Consolidated " + juce::String (static_cast<int> (clips.size())) + (clips.size() == 1 ? " clip" : " clips")
                    + " to audio (" + juce::String (seconds, 1) + " s); the originals are muted");
        return core::Result::success();
    }

    core::Result Studio::mergeMidiClips (const model::ClipMergeRequest& request, model::ClipMergeResult* outResult)
    {
        const auto plan = model::planClipMerge (song, request);
        if (! plan.valid)
        {
            const auto err = core::Result::failure (plan.blockers.empty() ? "Cannot merge the selected MIDI clips." : plan.blockers.front());
            setMessage (text (err.message()));
            return err;
        }

        auto before = song;
        const auto mixerBefore = song.mixer.size();
        const auto merged = model::applyClipMerge (song, plan, request);
        if (! merged.ok)
        {
            song = std::move (before);
            attachToSong();
            pushToEngine();
            const auto err = core::Result::failure (merged.error.empty() ? "Merge failed." : merged.error);
            setMessage (text (err.message()));
            return err;
        }

        checkpointFrom (std::move (before));
        if (song.mixer.size() > mixerBefore)
            autoChainNewChannels (mixerBefore);

        if (! merged.clipIds.empty())
            selectClip (merged.clipIds.front());
        if (! merged.patternIds.empty())
            selectPattern (merged.patternIds.front());
        if (merged.selectedInstrumentId != model::invalidId)
            selectInstrument (merged.selectedInstrumentId);

        if (outResult != nullptr)
            *outResult = merged;

        setMessage (text (merged.summary));
        return core::Result::success();
    }

    int Studio::splitPatternByChannel (model::Id patternId)
    {
        const auto* pattern = song.findPattern (patternId);
        if (pattern == nullptr)
            return 0;
        const auto name = text (pattern->name);
        auto before = song;
        const auto split = model::arrangements::splitByChannel (song, patternId);
        if (split.patterns.empty())
        {
            setMessage (name + " plays only one instrument: nothing to split");
            return 0;
        }
        checkpointFrom (std::move (before));
        changed();
        selectPattern (split.patterns.front());
        setMessage ("Split " + name + " into " + juce::String (static_cast<int> (split.patterns.size())) + " patterns, one per instrument");
        return static_cast<int> (split.patterns.size());
    }

    // ---- Two-microphone Phase Align (P3-E03, ADR-0173) ------------------------------------

    Studio::PhaseAlignTargetSnapshot Studio::capturePhaseAlignBaseline (model::Id targetTrackId) const
    {
        PhaseAlignTargetSnapshot snap;
        const auto* t = song.findTrack (targetTrackId);
        if (t == nullptr || t->kind != model::TrackKind::audio)
            return snap;
        snap.targetTrackId = targetTrackId;
        snap.clips = t->clips;
        snap.takeGroups = t->takeGroups;
        if (t->mixerChannel >= 0 && t->mixerChannel < static_cast<int> (song.mixer.size()))
            snap.invertPolarity = song.mixer[static_cast<size_t> (t->mixerChannel)].invertPolarity;
        snap.valid = true;
        return snap;
    }

    core::Result Studio::applyPhaseAlign (model::Id referenceTrackId, model::Id targetTrackId,
                                          int shiftSamples, double sampleRate, bool invertPolarity,
                                          const PhaseAlignTargetSnapshot* baseline)
    {
        if (referenceTrackId == model::invalidId || targetTrackId == model::invalidId || referenceTrackId == targetTrackId)
            return core::Result::failure ("Choose two different audio tracks for Reference A and Target B.");
        if (sampleRate < 8000.0)
            return core::Result::failure ("Invalid sample rate for Phase Align.");

        auto before = song;
        if (baseline != nullptr && baseline->valid && baseline->targetTrackId == targetTrackId)
        {
            if (auto* tgt = song.findTrack (targetTrackId))
            {
                tgt->clips = baseline->clips;
                tgt->takeGroups = baseline->takeGroups;
                if (tgt->mixerChannel >= 0 && tgt->mixerChannel < static_cast<int> (song.mixer.size()))
                    song.mixer[static_cast<size_t> (tgt->mixerChannel)].invertPolarity = baseline->invertPolarity;
            }
        }

        const double advanceSeconds = static_cast<double> (shiftSamples) / sampleRate;
        if (! model::editing::applyPhaseAlignCorrection (song, referenceTrackId, targetTrackId,
                                                         advanceSeconds, invertPolarity))
        {
            song = std::move (before);
            return core::Result::failure ("Could not apply Phase Align to the selected audio tracks.");
        }

        checkpointFrom (std::move (before));
        changed();
        const double ms = advanceSeconds * 1000.0;
        juce::String msg = "Phase Align applied: ";
        if (shiftSamples > 0)
            msg += "advanced Target B by +" + juce::String (shiftSamples) + " samples (+" + juce::String (ms, 2) + " ms)";
        else if (shiftSamples < 0)
            msg += "delayed Target B by " + juce::String (shiftSamples) + " samples (" + juce::String (ms, 2) + " ms)";
        else
            msg += "0 samples shift";
        if (invertPolarity)
            msg += ", polarity inverted (180 deg)";
        setMessage (msg);
        return core::Result::success();
    }

    core::Result Studio::resetPhaseAlign (const PhaseAlignTargetSnapshot& baseline)
    {
        if (! baseline.valid)
            return core::Result::failure ("No Phase Align baseline to restore.");
        auto* tgt = song.findTrack (baseline.targetTrackId);
        if (tgt == nullptr)
            return core::Result::failure ("Target track no longer exists.");

        auto before = song;
        tgt->clips = baseline.clips;
        tgt->takeGroups = baseline.takeGroups;
        if (tgt->mixerChannel >= 0 && tgt->mixerChannel < static_cast<int> (song.mixer.size()))
            song.mixer[static_cast<size_t> (tgt->mixerChannel)].invertPolarity = baseline.invertPolarity;

        checkpointFrom (std::move (before));
        changed();
        setMessage ("Phase Align reset on Target B");
        return core::Result::success();
    }

    // ---- Monophonic Lead-to-Double Vocal Align (P3-D01, ADR-0174) --------------------------

    core::Result Studio::applyVocalAlign (model::Id leadTrackId,
                                          const std::vector<VocalAlignRenderTarget>& targets)
    {
        if (leadTrackId == model::invalidId || song.findTrack (leadTrackId) == nullptr)
            return core::Result::failure ("Select a valid Lead vocal track.");
        if (targets.empty())
            return core::Result::failure ("Select at least one Double track to align.");

        // Validate and render new WAV files before mutating song state (atomic copy-on-write).
        struct PreparedFile
        {
            model::Id trackId = model::invalidId;
            juce::File file;
            double fromBeat = 0.0;
            double toBeat = 0.0;
            int strengthPct = 100;
        };
        std::vector<PreparedFile> prepared;
        prepared.reserve (targets.size());

        const auto folder = audioEditsFolder().getChildFile ("VocalAlign");
        for (const auto& t : targets)
        {
            if (t.doubleTrackId == model::invalidId || t.doubleTrackId == leadTrackId)
                return core::Result::failure ("Double track must be distinct from the Lead vocal track.");
            const auto* tr = song.findTrack (t.doubleTrackId);
            if (tr == nullptr || tr->kind != model::TrackKind::audio)
                return core::Result::failure ("Each Double target must be an audio track.");
            if (t.alignedBuffer.getNumSamples() <= 0 || t.sampleRate < 8000.0 || t.toBeat <= t.fromBeat + 1.0e-6)
                return core::Result::failure ("Invalid aligned audio buffer or range for Vocal Align.");

            const auto stem = juce::File::createLegalFileName (
                tr->name.empty() ? ("Double-" + std::to_string (t.doubleTrackId)) : text (tr->name));
            const auto outFile = folder.getNonexistentChildFile (
                stem + " aligned " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"), ".wav");
            if (const auto res = writeFloatWav (outFile, t.alignedBuffer, t.sampleRate); res.failed())
                return res;

            prepared.push_back ({ t.doubleTrackId, outFile, t.fromBeat, t.toBeat,
                                  static_cast<int> (std::llround (std::clamp (t.strength, 0.0, 1.0) * 100.0)) });
        }

        auto before = song;
        for (const auto& p : prepared)
        {
            model::editing::Range range;
            range.fromBeat = p.fromBeat;
            range.toBeat = p.toBeat;
            range.tracks = { p.trackId };
            (void) model::editing::erase (song, range, false);

            const auto clipId = song.addAudioClip (p.trackId, p.file.getFullPathName().toStdString(),
                                                   p.fromBeat, p.toBeat - p.fromBeat);
            if (auto* clip = song.findClip (clipId))
                clip->noteProcessing ("Vocal Align " + std::to_string (p.strengthPct) + "%");
        }

        checkpointFrom (std::move (before));
        changed();
        setMessage ("Vocal Align applied to " + juce::String (static_cast<int> (prepared.size()))
                    + (prepared.size() == 1 ? " double" : " doubles") + " (1 undo step; Lead untouched)");
        return core::Result::success();
    }

    // ---- Isolated Control Room / Monitor Bus (P2-1, ADR-0175) ------------------------------

    void Studio::setControlRoom (dsp::ControlRoomState state)
    {
        controlRoomConfig = state;
        audio.engineProcessor().setControlRoom (controlRoomConfig);

        auto* obj = new juce::DynamicObject();
        obj->setProperty ("enabled", state.enabled);
        obj->setProperty ("monitorLevelDb", static_cast<double> (state.monitorLevelDb));
        obj->setProperty ("dim", state.dim);
        obj->setProperty ("dimDb", static_cast<double> (state.dimDb));
        obj->setProperty ("mute", state.mute);
        obj->setProperty ("mono", state.mono);
        obj->setProperty ("swapLR", state.swapLR);
        obj->setProperty ("invertLeft", state.invertLeft);
        obj->setProperty ("activeSpeaker", state.activeSpeaker);
        for (int i = 0; i < 3; ++i)
        {
            obj->setProperty (("spkPair" + std::to_string (i)).c_str(), state.speakers[static_cast<size_t> (i)].outputPair);
            obj->setProperty (("spkTrim" + std::to_string (i)).c_str(), static_cast<double> (state.speakers[static_cast<size_t> (i)].trimDb));
        }
        obj->setProperty ("roomEqEnabled", state.roomEqEnabled);
        obj->setProperty ("lowFreqHz", static_cast<double> (state.lowFreqHz));
        obj->setProperty ("lowGainDb", static_cast<double> (state.lowGainDb));
        obj->setProperty ("midFreqHz", static_cast<double> (state.midFreqHz));
        obj->setProperty ("midQ", static_cast<double> (state.midQ));
        obj->setProperty ("midGainDb", static_cast<double> (state.midGainDb));
        obj->setProperty ("highFreqHz", static_cast<double> (state.highFreqHz));
        obj->setProperty ("highGainDb", static_cast<double> (state.highGainDb));
        obj->setProperty ("cueEnabled", state.cueEnabled);
        obj->setProperty ("cueOutputPair", state.cueOutputPair);
        obj->setProperty ("cueLevelDb", static_cast<double> (state.cueLevelDb));
        obj->setProperty ("cueDim", state.cueDim);

        juce::PropertiesFile settings (setup::appSettingsOptions());
        settings.setValue (setup::key::controlRoomJson, juce::JSON::toString (juce::var (obj), true));
        settings.saveIfNeeded();

        listeners.call (&Listener::transportChanged);
    }

    void Studio::publishTranslateReferenceBuffer()
    {
        if (! masterRef.valid())
        {
            audio.engineProcessor().setTranslateReference (nullptr);
            return;
        }
        auto buf = std::make_unique<dsp::TranslateReferenceBuffer>();
        const auto& src = *masterRef.audio;
        const int frames = src.getNumSamples();
        const int chs = src.getNumChannels();
        buf->left.assign (src.getReadPointer (0), src.getReadPointer (0) + frames);
        const float* rPtr = (chs > 1) ? src.getReadPointer (1) : src.getReadPointer (0);
        buf->right.assign (rPtr, rPtr + frames);
        buf->sampleRate = masterRef.sampleRate;
        buf->matchGainLinear = juce::Decibels::decibelsToGain (masterRef.matchGainDb);
        buf->generation = masterRef.generation;
        audio.engineProcessor().setTranslateReference (std::move (buf));
    }

    void Studio::setMasterReference (const juce::File& file, const juce::String& name,
                                     std::shared_ptr<const juce::AudioBuffer<float>> audioBuf,
                                     double sampleRate, float matchGainDb, bool matchMeasured)
    {
        ++masterRefGeneration;
        masterRef.file = file;
        masterRef.name = name;
        masterRef.audio = std::move (audioBuf);
        masterRef.sampleRate = sampleRate;
        masterRef.matchGainDb = matchGainDb;
        masterRef.matchMeasured = matchMeasured;
        masterRef.generation = masterRefGeneration;
        publishTranslateReferenceBuffer();
    }

    void Studio::updateMasterReferenceMatchGain (float matchGainDb, bool matchMeasured)
    {
        if (! masterRef.valid())
            return;
        if (std::abs (masterRef.matchGainDb - matchGainDb) < 0.01f && masterRef.matchMeasured == matchMeasured)
            return;
        ++masterRefGeneration;
        masterRef.matchGainDb = matchGainDb;
        masterRef.matchMeasured = matchMeasured;
        masterRef.generation = masterRefGeneration;
        publishTranslateReferenceBuffer();
    }

    void Studio::clearMasterReference()
    {
        ++masterRefGeneration;
        masterRef = {};
        if (translateState().source == dsp::TranslateSource::reference)
        {
            auto st = translateState();
            st.source = dsp::TranslateSource::mix;
            audio.engineProcessor().setTranslateState (st);
        }
        audio.engineProcessor().setTranslateReference (nullptr);
    }

    void Studio::setTranslatePreferences (TranslatePreferences prefs, bool persist)
    {
        translatePrefs = sanitizeTranslatePreferences (std::move (prefs));
        if (persist && ! translatePrefsInMemory)
        {
            juce::PropertiesFile settings (setup::appSettingsOptions());
            settings.setValue (setup::key::mrTranslateJson, serializeTranslatePreferences (translatePrefs));
            settings.saveIfNeeded();
        }
    }

    void Studio::setTranslateState (const dsp::TranslateControlState& state)
    {
        // Selecting Reference inside Mr Translate stops any legacy preview so two readers never sound together.
        if (state.source == dsp::TranslateSource::reference && isPreviewing())
            stopPreview();
        audio.engineProcessor().setTranslateState (state);
    }

    void Studio::disengageTranslate()
    {
        audio.engineProcessor().disengageTranslate();
        if (onTranslateDisengaged)
            onTranslateDisengaged();
    }

    // ---- Mix Snapshots (BL-3, ADR-0183) -----------------------------------------------------

    model::Id Studio::captureMixSnapshot (const juce::String& name)
    {
        if (song.mixSnapshots.size() >= model::Project::maxMixSnapshots)
        {
            setMessage ("This song already has the maximum of "
                        + juce::String (static_cast<int> (model::Project::maxMixSnapshots)) + " mix snapshots");
            return model::invalidId;
        }
        auto before = song;
        const auto trimmed = name.trim();
        const auto id = model::captureMixSnapshot (song, trimmed.toStdString());
        if (id == model::invalidId)
            return model::invalidId;
        checkpointFrom (std::move (before));
        changed();
        const auto* snap = song.findMixSnapshot (id);
        setMessage ("Captured mix snapshot: " + (snap != nullptr ? text (snap->name) : trimmed));
        return id;
    }

    bool Studio::recallMixSnapshot (model::Id id)
    {
        const auto* snap = song.findMixSnapshot (id);
        if (snap == nullptr)
            return false;
        const auto snapName = snap->name;
        auto before = song;
        if (! model::applyMixSnapshot (song, id))
            return false;
        checkpointFrom (std::move (before));
        changed();
        setMessage ("Recalled mix snapshot: " + text (snapName) + " (Ctrl+Z to undo)");
        return true;
    }

    bool Studio::renameMixSnapshot (model::Id id, const juce::String& name)
    {
        auto* snap = song.findMixSnapshot (id);
        const auto trimmed = name.trim().substring (0, 128);
        if (snap == nullptr || trimmed.isEmpty() || snap->name == trimmed.toStdString())
            return false;
        checkpoint();
        song.findMixSnapshot (id)->name = trimmed.toStdString();
        changed();
        setMessage ("Renamed mix snapshot to: " + trimmed);
        return true;
    }

    bool Studio::deleteMixSnapshot (model::Id id)
    {
        const auto it = std::find_if (song.mixSnapshots.begin(), song.mixSnapshots.end(),
                                      [id] (const model::MixSnapshot& s) { return s.id == id; });
        if (it == song.mixSnapshots.end())
            return false;
        const auto snapName = it->name;
        checkpoint();
        song.mixSnapshots.erase (std::remove_if (song.mixSnapshots.begin(), song.mixSnapshots.end(),
                                                 [id] (const model::MixSnapshot& s) { return s.id == id; }),
                                 song.mixSnapshots.end());
        changed();
        setMessage ("Deleted mix snapshot: " + text (snapName));
        return true;
    }
}
