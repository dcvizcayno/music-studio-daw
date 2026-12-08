// Measured checks for "Test Scripts Music Studio DAW.md" (the OpenDAW parity QA script).
//
// Each TEST_CASE is named after the script case it measures ("EXP-01 ..."). They build the
// script's fixtures in code (T timing, W waveform, S stems, tones and impulses), render the
// song offline through the same player and exporter the app uses, and check the script's
// pass conditions with numbers. Measurements are also written to $MS_QA_OUT/measurements.tsv
// when that variable is set, for the QA report.
//
// What these do not cover: anything that needs an audio or MIDI device, a person listening,
// another operating system, or an Anthropic key. The QA report lists those separately.

#include "AudioEdit.h"
#include "Export.h"
#include "MidiImport.h"
#include "ProjectFile.h"
#include "Video.h"

#include <ms/dsp/Loudness.h>
#include <ms/engine/SoundFonts.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/NoteTools.h>
#include <ms/model/Routing.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <fstream>

using namespace ms;

namespace
{
    constexpr double rate = 48000.0;
    constexpr double pi = 3.14159265358979323846;

    // Measurement log ----------------------------------------------------------------------
    void note (const std::string& caseId, const std::string& what, double value)
    {
        const auto dir = juce::SystemStats::getEnvironmentVariable ("MS_QA_OUT", {});
        if (dir.isEmpty())
            return;
        std::ofstream out (juce::File (dir).getChildFile ("measurements.tsv").getFullPathName().toStdString(), std::ios::app);
        out << caseId << '\t' << what << '\t' << value << '\n';
    }

    struct TempDir
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-qa-" + juce::Uuid().toString());
        TempDir() { dir.createDirectory(); }
        ~TempDir() { dir.deleteRecursively(); }
        [[nodiscard]] juce::File operator/ (const char* name) const { return dir.getChildFile (name); }
    };

    double db (double linear) { return 20.0 * std::log10 (std::max (linear, 1.0e-12)); }

    // Fixtures -----------------------------------------------------------------------------
    juce::File writeWav (const juce::File& f, const juce::AudioBuffer<float>& audio, double sr = rate)
    {
        REQUIRE (app::writeFloatWav (f, audio, sr).ok());
        return f;
    }

    /** T: 8 s stereo, a 30 ms cue on every beat of four bars at 120 BPM, -12 dBFS. Left and
        right have different pitches; the first cue of each bar is higher. */
    juce::AudioBuffer<float> timingFixture()
    {
        const int n = static_cast<int> (8.0 * rate);
        juce::AudioBuffer<float> b (2, n);
        b.clear();
        const float amp = 0.25f;   // -12 dBFS
        for (int beat = 0; beat < 16; ++beat)
        {
            const bool downbeat = beat % 4 == 0;
            const double fl = downbeat ? 1760.0 : 880.0, fr = downbeat ? 2640.0 : 1320.0;
            const int start = static_cast<int> (beat * 0.5 * rate);
            for (int i = 0; i < static_cast<int> (0.03 * rate); ++i)
            {
                const double t = i / rate;
                const auto env = static_cast<float> (1.0 - i / (0.03 * rate));
                b.setSample (0, start + i, amp * env * static_cast<float> (std::sin (2 * pi * fl * t)));
                b.setSample (1, start + i, amp * env * static_cast<float> (std::sin (2 * pi * fr * t)));
            }
        }
        return b;
    }

    juce::AudioBuffer<float> tone (double seconds, double hzLeft, double hzRight, float amp = 0.25f, double sr = rate)
    {
        const int n = static_cast<int> (seconds * sr);
        juce::AudioBuffer<float> b (2, n);
        for (int i = 0; i < n; ++i)
        {
            b.setSample (0, i, amp * static_cast<float> (std::sin (2 * pi * hzLeft * i / sr)));
            b.setSample (1, i, amp * static_cast<float> (std::sin (2 * pi * hzRight * i / sr)));
        }
        return b;
    }

    juce::AudioBuffer<float> impulse (double seconds, double atSeconds = 0.0, float amp = 0.5f)
    {
        juce::AudioBuffer<float> b (2, static_cast<int> (seconds * rate));
        b.clear();
        const int at = static_cast<int> (atSeconds * rate);
        b.setSample (0, at, amp);
        b.setSample (1, at, amp);
        return b;
    }

    /** Onsets (seconds) where the absolute signal rises over `threshold` after `gap` s of quiet. */
    std::vector<double> onsets (const juce::AudioBuffer<float>& b, int channel, float threshold, double gap = 0.1, double sr = rate)
    {
        std::vector<double> found;
        int quiet = static_cast<int> (gap * sr);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            if (std::abs (b.getSample (channel, i)) > threshold)
            {
                if (quiet >= static_cast<int> (gap * sr))
                    found.push_back (i / sr);
                quiet = 0;
            }
            else
                ++quiet;
        }
        return found;
    }

    /** Sample index for a time, clamped to the buffer before converting (no int overflow). */
    int sampleAt (const juce::AudioBuffer<float>& b, double seconds, double sr)
    {
        return static_cast<int> (std::clamp (seconds * sr, 0.0, static_cast<double> (b.getNumSamples())));
    }

    double rms (const juce::AudioBuffer<float>& b, int channel, double from, double to, double sr = rate)
    {
        const int a = sampleAt (b, from, sr), z = sampleAt (b, to, sr);
        double sum = 0.0;
        for (int i = a; i < z; ++i)
            sum += b.getSample (channel, i) * b.getSample (channel, i);
        return z > a ? std::sqrt (sum / (z - a)) : 0.0;
    }

    double peak (const juce::AudioBuffer<float>& b, double from = 0.0, double to = 1.0e9, double sr = rate)
    {
        const int a = sampleAt (b, from, sr), z = sampleAt (b, to, sr);
        float p = 0.0f;
        for (int c = 0; c < b.getNumChannels(); ++c)
            for (int i = a; i < z; ++i)
                p = std::max (p, std::abs (b.getSample (c, i)));
        return p;
    }

    /** Level of one frequency (Goertzel), over [from, to) seconds of a channel. */
    double magnitudeAt (const juce::AudioBuffer<float>& b, int channel, double hz, double from, double to, double sr = rate)
    {
        const int a = sampleAt (b, from, sr), z = sampleAt (b, to, sr);
        const double w = 2 * pi * hz / sr, c = 2 * std::cos (w);
        double s1 = 0, s2 = 0;
        for (int i = a; i < z; ++i)
        {
            const double s0 = b.getSample (channel, i) + c * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double power = s1 * s1 + s2 * s2 - c * s1 * s2;
        return std::sqrt (std::max (0.0, power)) * 2.0 / std::max (1, z - a);
    }

    /** Strongest frequency between lo and hi Hz (1 Hz steps, then refined). */
    double dominantHz (const juce::AudioBuffer<float>& b, int channel, double lo, double hi, double from, double to)
    {
        double best = lo, bestMag = -1;
        for (double f = lo; f <= hi; f += 2.0)
            if (const auto m = magnitudeAt (b, channel, f, from, to); m > bestMag)
                bestMag = m, best = f;
        for (double f = best - 2.0; f <= best + 2.0; f += 0.1)
            if (const auto m = magnitudeAt (b, channel, f, from, to); m > bestMag)
                bestMag = m, best = f;
        return best;
    }

    // Songs --------------------------------------------------------------------------------
    /** A channel at unity, centre. Returns its index. */
    int addChannel (model::Project& song, const std::string& name)
    {
        model::MixerChannel ch;
        ch.name = name;
        ch.volume = 1.0f;
        song.mixer.push_back (ch);
        return static_cast<int> (song.mixer.size()) - 1;
    }

    /** A track on its own unity channel playing `file` from `startBeat`. */
    model::Id addAudio (model::Project& song, const std::string& name, const juce::File& file, double startBeat, double lengthBeats, int* channel = nullptr)
    {
        const auto t = song.addTrack (name, model::TrackKind::audio);
        const auto ch = addChannel (song, name);
        song.findTrack (t)->mixerChannel = ch;
        song.addAudioClip (t, file.getFullPathName().toStdString(), startBeat, lengthBeats);
        if (channel != nullptr)
            *channel = ch;
        return t;
    }

    model::Project emptySong()
    {
        model::Project song;
        song.bpm = 120.0;
        song.loopEnabled = false;
        return song;
    }

    juce::AudioBuffer<float> render (const model::Project& song, double fromBeat, double toBeat, double tail = 0.0, double sr = rate)
    {
        juce::AudioBuffer<float> out (2, 0);
        std::vector<std::vector<float>> data (2);
        app::renderSong (song, fromBeat, toBeat, tail, sr, [&] (juce::AudioBuffer<float>& block, int n)
        {
            for (int c = 0; c < 2; ++c)
                data[(size_t) c].insert (data[(size_t) c].end(), block.getReadPointer (std::min (c, block.getNumChannels() - 1)),
                                         block.getReadPointer (std::min (c, block.getNumChannels() - 1)) + n);
            return true;
        });
        out.setSize (2, static_cast<int> (data[0].size()));
        for (int c = 0; c < 2; ++c)
            out.copyFrom (c, 0, data[(size_t) c].data(), static_cast<int> (data[(size_t) c].size()));
        return out;
    }

    struct Read
    {
        juce::AudioBuffer<float> audio;
        double sampleRate = 0.0;
        int bits = 0;
        juce::String format;
    };

    Read readBack (const juce::File& f)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));
        REQUIRE (reader != nullptr);
        Read r;
        r.sampleRate = reader->sampleRate;
        r.bits = static_cast<int> (reader->bitsPerSample);
        r.format = reader->getFormatName();
        r.audio.setSize (static_cast<int> (reader->numChannels), static_cast<int> (reader->lengthInSamples));
        reader->read (&r.audio, 0, static_cast<int> (reader->lengthInSamples), 0, true, true);
        return r;
    }

    app::ExportOptions plainExport (double fromBeat, double toBeat)
    {
        app::ExportOptions o;
        o.fromBeat = fromBeat;
        o.toBeat = toBeat;
        o.tailSeconds = 0.0;
        o.bitDepth = 32;
        o.dither = false;
        o.masterEffects = true;
        return o;
    }
}

// =========================================================================================
// EXP · export
// =========================================================================================

TEST_CASE ("EXP-01 Lossless mix and range accuracy", "[qa][exp]")
{
    TempDir tmp;
    auto song = emptySong();
    const auto t = writeWav (tmp / "T.wav", timingFixture());
    addAudio (song, "T", t, 0.0, 16.0);

    struct Variant { const char* name; double from, to; int bits; int frames; int firstCueBeat; int cues; };
    const Variant variants[] = { { "whole song float", 0.0, 16.0, 32, 384000, 0, 16 },
                                 { "loop bars 2-4 24-bit", 4.0, 12.0, 24, 192000, 4, 8 },
                                 { "time selection bar 3 16-bit", 8.0, 12.0, 16, 96000, 8, 4 } };
    for (const auto& v : variants)
    {
        auto o = plainExport (v.from, v.to);
        o.bitDepth = v.bits;
        const auto file = tmp.dir.getChildFile (juce::String (v.name).replaceCharacter (' ', '_') + ".wav");
        const auto out = app::exportSong (song, file, o);
        INFO (v.name << ": " << out.result.message());
        REQUIRE (out.result.ok());
        const auto r = readBack (file);
        note ("EXP-01", std::string (v.name) + " frames", r.audio.getNumSamples());
        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("MS_QA_OUT", {}); dir.isNotEmpty())
            file.copyFileTo (juce::File (dir).getChildFile ("EXP-01-" + file.getFileName()));
        CHECK (r.sampleRate == rate);
        CHECK (r.bits == v.bits);
        CHECK (r.audio.getNumSamples() == v.frames);
        const auto found = onsets (r.audio, 0, 0.02f);
        note ("EXP-01", std::string (v.name) + " cues", static_cast<double> (found.size()));
        CHECK (static_cast<int> (found.size()) == v.cues);
        // The first cue of the range starts it: compare sample by sample with the fixture.
        const auto src = timingFixture();
        const int srcFrom = static_cast<int> (v.from * 0.5 * rate);
        float worst = 0.0f;
        int firstNonZero = -1;
        for (int i = 0; i < r.audio.getNumSamples(); ++i)
        {
            if (firstNonZero < 0 && r.audio.getSample (0, i) != 0.0f)
                firstNonZero = i;
            worst = std::max (worst, std::abs (r.audio.getSample (0, i) - src.getSample (0, srcFrom + i)));
        }
        note ("EXP-01", std::string (v.name) + " first non-zero frame", firstNonZero);
        note ("EXP-01", std::string (v.name) + " largest difference from fixture (dBFS)", db (worst));
        CHECK (db (worst) < (v.bits == 16 ? -80.0 : -120.0));
        // Channel order: left carries the lower of each pair of pitches.
        CHECK (dominantHz (r.audio, 0, 500, 3000, 0.0, 0.03) < dominantHz (r.audio, 1, 500, 3000, 0.0, 0.03));
    }
}

TEST_CASE ("EXP-02 Export format and rate matrix", "[qa][exp]")
{
    TempDir tmp;
    auto song = emptySong();
    addAudio (song, "T", writeWav (tmp / "T.wav", timingFixture()), 0.0, 16.0);

    int written = 0, refused = 0;
    auto attempt = [&] (app::ExportFormat format, int bits, double sr, int quality, int kbps) -> app::ExportResult
    {
        auto o = plainExport (0.0, 4.0);
        o.format = format;
        o.bitDepth = bits;
        o.sampleRate = sr;
        o.oggQualityIndex = quality;
        o.mp3Kbps = kbps;
        o.lameExecutable = app::findLame();
        const auto name = juce::String (app::extensionFor (format)).substring (1) + "_" + juce::String (bits) + "_" + juce::String (sr) + "_" + juce::String (quality) + "_" + juce::String (kbps);
        return app::exportSong (song, tmp.dir.getChildFile (name + app::extensionFor (format)), o);
    };

    for (const auto sr : { 44100.0, 48000.0, 88200.0, 96000.0 })
    {
        for (const auto bits : { 16, 24, 32 })
        {
            const auto out = attempt (app::ExportFormat::wav, bits, sr, 0, 0);
            INFO ("WAV " << bits << " @ " << sr << ": " << out.result.message());
            REQUIRE (out.result.ok());
            const auto r = readBack (out.files[0]);
            CHECK (r.sampleRate == sr);
            CHECK (r.bits == bits);
            CHECK (std::abs (r.audio.getNumSamples() - 2.0 * sr) < 2);
            ++written;
        }
        for (const auto bits : { 16, 24 })
        {
            const auto out = attempt (app::ExportFormat::flac, bits, sr, 0, 0);
            INFO ("FLAC " << bits << " @ " << sr << ": " << out.result.message());
            REQUIRE (out.result.ok());
            const auto r = readBack (out.files[0]);
            CHECK (r.sampleRate == sr);
            CHECK (r.bits == bits);
            ++written;
        }
    }
    for (int q = 0; q <= 10; ++q)
    {
        const auto out = attempt (app::ExportFormat::ogg, 16, 48000.0, q, 0);
        INFO ("OGG q" << q << ": " << out.result.message());
        CHECK (out.result.ok());
        if (out.result.ok())
        {
            const auto r = readBack (out.files[0]);
            CHECK (r.sampleRate == 48000.0);
            CHECK (std::abs (r.audio.getNumSamples() - 96000) < 4096);
            ++written;
        }
    }
    for (const auto sr : { 44100.0, 88200.0, 96000.0 })
    {
        const auto out = attempt (app::ExportFormat::ogg, 16, sr, 6, 0);
        note ("EXP-02", "OGG at " + std::to_string ((int) sr) + " ok", out.result.ok() ? 1 : 0);
        if (out.result.ok())
        {
            const auto r = readBack (out.files[0]);
            note ("EXP-02", "OGG at " + std::to_string ((int) sr) + " decoded rate", r.sampleRate);
            CHECK (r.sampleRate == sr);   // no silent substitution
        }
        else
        {
            CHECK (out.result.message().size() > 0);
            ++refused;
        }
    }
    if (app::findLame().existsAsFile())
    {
        for (const auto sr : { 44100.0, 48000.0 })
            for (const auto kbps : { 128, 192, 256, 320 })
            {
                const auto out = attempt (app::ExportFormat::mp3, 16, sr, 0, kbps);
                INFO ("MP3 " << kbps << " @ " << sr << ": " << out.result.message());
                CHECK (out.result.ok());
                if (out.result.ok())
                {
                    CHECK (out.files[0].getSize() > 0);   // JUCE reads no MP3 here: the QA report decodes them with FFmpeg
                    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("MS_QA_OUT", {}); dir.isNotEmpty())
                        out.files[0].copyFileTo (juce::File (dir).getChildFile ("EXP-02-" + out.files[0].getFileName()));
                    // About 1 s at this bit rate (frames and padding aside).
                    note ("EXP-02", "MP3 " + std::to_string (kbps) + " kbps @ " + std::to_string ((int) sr) + " bytes for 2 s", static_cast<double> (out.files[0].getSize()));
                    ++written;
                }
            }
        for (const auto sr : { 88200.0, 96000.0 })
        {
            const auto out = attempt (app::ExportFormat::mp3, 16, sr, 0, 320);
            note ("EXP-02", "MP3 at " + std::to_string ((int) sr) + " ok", out.result.ok() ? 1 : 0);
            // MP3 cannot hold these rates: a clear refusal, never a silently resampled file.
            CHECK_FALSE (out.result.ok());
            if (! out.result.ok())
            {
                CHECK (out.result.message().size() > 0);
                note ("EXP-02", "MP3 at " + std::to_string ((int) sr) + " refused: " + out.result.message(), 0);
                ++refused;
            }
        }
    }
    else
        note ("EXP-02", "LAME not installed: MP3 variants skipped", 0);
    note ("EXP-02", "files written", written);
    note ("EXP-02", "combinations refused with a message", refused);
}

TEST_CASE ("EXP-03 Stem topology, names and sum (S fixture)", "[qa][exp][stems]")
{
    TempDir tmp;
    auto song = emptySong();
    // S: Kick and Bass -> Band; Guitar -> Master; Excluded -> nowhere; Guitar and Bass send to a
    // shared linear delay return.
    int kick = 0, bass = 0, guitar = 0, excluded = 0;
    addAudio (song, "Kick", writeWav (tmp / "kick.wav", tone (2.0, 60, 60, 0.2f)), 0.0, 4.0, &kick);
    addAudio (song, "Bass", writeWav (tmp / "bass.wav", tone (2.0, 110, 110, 0.2f)), 0.0, 4.0, &bass);
    addAudio (song, "Guitar", writeWav (tmp / "gtr.wav", tone (2.0, 330, 440, 0.2f)), 0.0, 4.0, &guitar);
    addAudio (song, "Excluded", writeWav (tmp / "exc.wav", tone (2.0, 1000, 1000, 0.2f)), 0.0, 4.0, &excluded);
    const int band = model::routing::addBus (song, "Band");
    const int ret = model::routing::addBus (song, "Return");
    REQUIRE (band > 0);
    REQUIRE (ret > 0);
    song.mixer[(size_t) band].volume = 1.0f;
    song.mixer[(size_t) ret].volume = 1.0f;
    REQUIRE (model::routing::setOutput (song, kick, band));
    REQUIRE (model::routing::setOutput (song, bass, band));
    REQUIRE (model::routing::setDirectOut (song, excluded, -1));
    const auto delay = song.addEffect (ret, "delay");
    REQUIRE (delay != model::invalidId);
    auto& fx = song.mixer[(size_t) ret].effects.back();
    fx.params["sync"] = 0.0f;
    fx.params["freeTime"] = 250.0f;
    fx.params["feedback"] = 0.0f;
    fx.params["mix"] = 1.0f;
    fx.params["tone"] = 20000.0f;
    REQUIRE (model::routing::addSend (song, guitar, ret, 0.5f));
    REQUIRE (model::routing::addSend (song, bass, ret, 0.5f));

    for (const auto mode : { app::StemMode::tracks, app::StemMode::buses })
    {
        auto o = plainExport (0.0, 4.0);
        o.tailSeconds = 1.0;   // the delay's decay
        o.masterEffects = false;
        o.stems = mode;
        o.stemNames = "{project}-{n}-{name}";
        const auto file = tmp.dir.getChildFile (mode == app::StemMode::tracks ? "TrackMix.wav" : "BusMix.wav");
        const auto out = app::exportSong (song, file, o);
        INFO (out.result.message());
        REQUIRE (out.result.ok());
        const char* label = mode == app::StemMode::tracks ? "per track" : "per bus";

        std::set<juce::String> names;
        for (size_t i = 1; i < out.files.size(); ++i)
        {
            names.insert (out.files[i].getFileName());
            note ("EXP-03", std::string (label) + " stem " + out.files[i].getFileName().toStdString(), 1);
        }
        CHECK (names.size() == out.files.size() - 1);   // unique names

        const auto mix = readBack (out.files[0]);
        juce::AudioBuffer<float> sum (2, mix.audio.getNumSamples());
        sum.clear();
        for (size_t i = 1; i < out.files.size(); ++i)
        {
            const auto stem = readBack (out.files[i]);
            REQUIRE (stem.audio.getNumSamples() == mix.audio.getNumSamples());
            for (int c = 0; c < 2; ++c)
                sum.addFrom (c, 0, stem.audio, c, 0, sum.getNumSamples());
            if (out.files[i].getFileName().containsIgnoreCase ("Excluded"))
            {
                note ("EXP-03", std::string (label) + " Excluded stem peak dBFS", db (peak (stem.audio)));
                CHECK (mode == app::StemMode::tracks);   // never a bus stem
                CHECK (peak (stem.audio) == 0.0);        // silent: it reaches nothing
            }
        }
        float residual = 0.0f;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < sum.getNumSamples(); ++i)
                residual = std::max (residual, std::abs (sum.getSample (c, i) - mix.audio.getSample (c, i)));
        note ("EXP-03", std::string (label) + " stem count", static_cast<double> (out.files.size() - 1));
        note ("EXP-03", std::string (label) + " null residual dBFS", db (residual));
        CHECK (peak (mix.audio) > 0.05);
        CHECK (db (residual) <= -80.0);
        // The excluded track never reaches the mix.
        CHECK (magnitudeAt (mix.audio, 0, 1000, 0.2, 1.8) < 1.0e-4);
    }
}

TEST_CASE ("EXP-04 Master processing defaults, normalization and dither", "[qa][exp]")
{
    TempDir tmp;
    const app::ExportOptions defaults;
    CHECK (defaults.masterEffects);           // mix: master on by default
    CHECK_FALSE (defaults.masterEffectsOnStems);   // stems: master off by default

    auto song = emptySong();
    addAudio (song, "Quiet", writeWav (tmp / "q.wav", tone (2.0, 440, 440, 0.05f)), 0.0, 4.0);
    REQUIRE (song.addEffect (0, "filter") != model::invalidId);
    song.mixer[0].effects.back().params["cutoff"] = 200.0f;   // a master effect you cannot miss

    auto o = plainExport (0.0, 4.0);
    const auto on = app::exportSong (song, tmp / "on.wav", o);
    o.masterEffects = false;
    const auto off = app::exportSong (song, tmp / "off.wav", o);
    REQUIRE (on.result.ok());
    REQUIRE (off.result.ok());
    const auto a = readBack (on.files[0]), b = readBack (off.files[0]);
    note ("EXP-04", "440 Hz with master LPF on", db (magnitudeAt (a.audio, 0, 440, 0.5, 1.5)));
    note ("EXP-04", "440 Hz with master LPF off", db (magnitudeAt (b.audio, 0, 440, 0.5, 1.5)));
    CHECK (magnitudeAt (a.audio, 0, 440, 0.5, 1.5) < 0.5 * magnitudeAt (b.audio, 0, 440, 0.5, 1.5));

    o.normalize = app::Normalize::peak;
    o.ceilingDbtp = -1.0f;
    const auto norm = app::exportSong (song, tmp / "norm.wav", o);
    REQUIRE (norm.result.ok());
    const auto n = readBack (norm.files[0]);
    note ("EXP-04", "peak before normalize dBFS", db (peak (b.audio)));
    note ("EXP-04", "peak after normalize dBFS", db (peak (n.audio)));
    CHECK (peak (n.audio) > peak (b.audio) * 4.0);
    CHECK (db (peak (n.audio)) <= -0.9);

    // Dither on a low-level fade at 16 bits changes the quantization; at 32-bit float the option does nothing.
    auto fadeSong = emptySong();
    auto fade = tone (2.0, 440, 440, 0.0005f);
    fade.applyGainRamp (0, fade.getNumSamples(), 1.0f, 0.0f);
    addAudio (fadeSong, "Fade", writeWav (tmp / "fade.wav", fade), 0.0, 4.0);
    auto d = plainExport (0.0, 4.0);
    d.bitDepth = 16;
    d.dither = false;
    const auto plain16 = app::exportSong (fadeSong, tmp / "plain16.wav", d);
    d.dither = true;
    const auto dith16 = app::exportSong (fadeSong, tmp / "dith16.wav", d);
    d.format = app::ExportFormat::flac;
    const auto dithFlac = app::exportSong (fadeSong, tmp / "dith16.flac", d);
    d.format = app::ExportFormat::wav;
    d.bitDepth = 32;
    const auto f32a = app::exportSong (fadeSong, tmp / "f32a.wav", d);
    d.dither = false;
    const auto f32b = app::exportSong (fadeSong, tmp / "f32b.wav", d);
    REQUIRE (plain16.result.ok());
    REQUIRE (dith16.result.ok());
    REQUIRE (dithFlac.result.ok());
    const auto p = readBack (plain16.files[0]), q = readBack (dith16.files[0]);
    int differing = 0;
    for (int i = 0; i < p.audio.getNumSamples(); ++i)
        differing += p.audio.getSample (0, i) != q.audio.getSample (0, i) ? 1 : 0;
    note ("EXP-04", "16-bit samples changed by dither", differing);
    CHECK (differing > 1000);
    const auto fa = readBack (f32a.files[0]), fb = readBack (f32b.files[0]);
    int floatDiff = 0;
    for (int i = 0; i < fa.audio.getNumSamples(); ++i)
        floatDiff += fa.audio.getSample (0, i) != fb.audio.getSample (0, i) ? 1 : 0;
    note ("EXP-04", "32-bit float samples changed by dither option", floatDiff);
    CHECK (floatDiff == 0);
}

TEST_CASE ("EXP-05 Loudness report, silence, hot mix and failed exports", "[qa][exp]")
{
    TempDir tmp;
    auto song = emptySong();
    // 30 s of varying programme: alternating 3 s sections at two levels.
    juce::AudioBuffer<float> prog (2, static_cast<int> (30.0 * rate));
    for (int i = 0; i < prog.getNumSamples(); ++i)
    {
        const double t = i / rate;
        const float amp = (static_cast<int> (t / 3.0) % 2 == 0) ? 0.3f : 0.08f;
        prog.setSample (0, i, amp * static_cast<float> (std::sin (2 * pi * 220 * t) + 0.3 * std::sin (2 * pi * 1500 * t)));
        prog.setSample (1, i, amp * static_cast<float> (std::sin (2 * pi * 330 * t)));
    }
    addAudio (song, "Programme", writeWav (tmp / "prog.wav", prog), 0.0, 60.0);
    const auto out = app::exportSong (song, tmp / "prog-mix.wav", plainExport (0.0, 60.0));
    REQUIRE (out.result.ok());
    note ("EXP-05", "report integrated LUFS", out.report.integratedLufs);
    note ("EXP-05", "report LRA LU", out.report.loudnessRange);
    note ("EXP-05", "report true peak dBTP", out.report.truePeakDbtp);
    // The independent meter (FFmpeg ebur128) is run on prog-mix.wav by the QA script; keep a copy.
    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("MS_QA_OUT", {}); dir.isNotEmpty())
        out.files[0].copyFileTo (juce::File (dir).getChildFile ("EXP-05-programme.wav"));

    // Hot mix: a near full-scale float signal over 0 dBFS triggers the true-peak warning.
    auto hot = emptySong();
    addAudio (hot, "Hot", writeWav (tmp / "hot.wav", tone (4.0, 997, 997, 1.4f)), 0.0, 8.0);
    const auto hotOut = app::exportSong (hot, tmp / "hot-mix.wav", plainExport (0.0, 8.0));
    REQUIRE (hotOut.result.ok());
    const auto hotCheck = app::releaseCheck (hotOut.report, { "Streaming", -14.0f, -1.0f });
    note ("EXP-05", "hot mix true peak dBTP", hotOut.report.truePeakDbtp);
    note ("EXP-05", "hot mix release-check lines", static_cast<double> (hotCheck.size()));
    bool warnsPeak = false;
    for (const auto& line : hotCheck)
        warnsPeak = warnsPeak || juce::String (line).containsIgnoreCase ("peak") || juce::String (line).containsIgnoreCase ("clip");
    CHECK (warnsPeak);

    // Silence: a meaningful no-signal result.
    auto silent = emptySong();
    juce::AudioBuffer<float> zero (2, static_cast<int> (4.0 * rate));
    zero.clear();
    addAudio (silent, "Silent", writeWav (tmp / "zero.wav", zero), 0.0, 8.0);
    const auto silentOut = app::exportSong (silent, tmp / "silent-mix.wav", plainExport (0.0, 8.0));
    note ("EXP-05", "silent export ok", silentOut.result.ok() ? 1 : 0);
    if (silentOut.result.ok())
    {
        const auto lines = app::releaseCheck (silentOut.report, { "Streaming", -14.0f, -1.0f });
        juce::String all;
        for (const auto& l : lines)
            all << l << " | ";
        note ("EXP-05", "silent release check: " + all.toStdString(), silentOut.report.integratedLufs);
        CHECK (silentOut.report.integratedLufs <= -69.0f);
        CHECK_FALSE (lines.empty());
    }

    // Cancel: no file appears.
    const auto cancelled = app::exportSong (song, tmp / "cancelled.wav", plainExport (0.0, 60.0), [] (float p) { return p < 0.3f; });
    CHECK_FALSE (cancelled.result.ok());
    CHECK_FALSE ((tmp / "cancelled.wav").exists());

    // A destination that cannot be written fails with a message and leaves nothing behind.
    const auto denied = tmp / "denied";
    denied.createDirectory();
    denied.setReadOnly (true, false);
    const auto deniedOut = app::exportSong (song, denied.getChildFile ("mix.wav"), plainExport (0.0, 4.0));
    note ("EXP-05", "denied destination refused", deniedOut.result.ok() ? 0 : 1);
    note ("EXP-05", "denied destination message: " + deniedOut.result.message(), 0);
   #if ! JUCE_WINDOWS   // a read-only attribute does not stop new files in a Windows folder
    if (! denied.hasWriteAccess())   // root ignores folder permissions, so this only runs as a normal user
    {
        CHECK_FALSE (deniedOut.result.ok());
        CHECK_FALSE (denied.getChildFile ("mix.wav").exists());
    }
   #endif
    denied.setReadOnly (false, false);

    // Retry to a fresh writable path plays normally.
    const auto retry = app::exportSong (song, tmp / "retry.wav", plainExport (0.0, 4.0));
    REQUIRE (retry.result.ok());
    CHECK (peak (readBack (retry.files[0]).audio) > 0.05);

    // An empty range is refused rather than writing an empty file.
    auto empty = plainExport (8.0, 8.0);
    const auto emptyOut = app::exportSong (song, tmp / "empty.wav", empty);
    note ("EXP-05", "empty range refused", emptyOut.result.ok() ? 0 : 1);
    note ("EXP-05", "empty range message: " + emptyOut.result.message(), 0);
    CHECK_FALSE (emptyOut.result.ok());
    CHECK (juce::String (emptyOut.result.message()).contains ("range"));   // says what is wrong
}

// =========================================================================================
// FX · built-in effects
// =========================================================================================

namespace
{
    /** A song with one track playing `audio`, with one effect of `type` on its channel. */
    model::Project fxSong (const TempDir& tmp, const juce::AudioBuffer<float>& audio, const std::string& type,
                           const std::map<std::string, float>& params, double bpm = 120.0)
    {
        auto song = emptySong();
        song.bpm = bpm;
        int ch = 0;
        const auto beats = audio.getNumSamples() / rate * bpm / 60.0;
        addAudio (song, "Src", writeWav (tmp.dir.getChildFile (juce::Uuid().toString() + ".wav"), audio), 0.0, beats, &ch);
        if (! type.empty())
        {
            REQUIRE (song.addEffect (ch, type) != model::invalidId);
            for (const auto& [k, v] : params)
                song.mixer[(size_t) ch].effects.back().params[k] = v;
        }
        return song;
    }
}

TEST_CASE ("FX-02 Reverb tail and delay timing", "[qa][fx]")
{
    TempDir tmp;
    const auto imp = impulse (4.0, 0.1);

    // Delay, Free at 250 ms.
    {
        const auto song = fxSong (tmp, imp, "delay", { { "sync", 0.0f }, { "freeTime", 250.0f }, { "feedback", 0.3f }, { "mix", 0.5f }, { "tone", 20000.0f } });
        const auto out = render (song, 0.0, 8.0);
        const auto hits = onsets (out, 0, 0.01f, 0.05);
        REQUIRE (hits.size() >= 2);
        note ("FX-02", "free 250 ms tap ms", (hits[1] - hits[0]) * 1000.0);
        CHECK (std::abs ((hits[1] - hits[0]) - 0.25) < 0.005);
    }
    // Delay, Sync at a quarter note: 500 ms at 120 BPM, 1000 ms at 60 BPM.
    for (const auto bpm : { 120.0, 60.0 })
    {
        const auto song = fxSong (tmp, imp, "delay", { { "sync", 1.0f }, { "time", 1.0f }, { "feedback", 0.3f }, { "mix", 0.5f }, { "tone", 20000.0f } }, bpm);
        const auto out = render (song, 0.0, 4.0 * bpm / 60.0);
        const auto hits = onsets (out, 0, 0.01f, 0.05);
        REQUIRE (hits.size() >= 2);
        note ("FX-02", "sync 1/4 at " + std::to_string ((int) bpm) + " BPM tap ms", (hits[1] - hits[0]) * 1000.0);
        CHECK (std::abs ((hits[1] - hits[0]) - 60.0 / bpm) < 0.005);
    }
    // Feedback extends repeats.
    {
        auto count = [&] (float fb)
        {
            const auto song = fxSong (tmp, imp, "delay", { { "sync", 0.0f }, { "freeTime", 250.0f }, { "feedback", fb }, { "mix", 0.5f }, { "tone", 20000.0f } });
            return onsets (render (song, 0.0, 8.0), 0, 0.002f, 0.05).size();
        };
        const auto low = count (0.2f), high = count (0.8f);
        note ("FX-02", "repeats over -54 dB at feedback 0.2", static_cast<double> (low));
        note ("FX-02", "repeats over -54 dB at feedback 0.8", static_cast<double> (high));
        CHECK (high > low);
    }
    // Bypass restores the dry impulse.
    {
        auto song = fxSong (tmp, imp, "delay", { { "sync", 0.0f }, { "freeTime", 250.0f }, { "mix", 0.5f } });
        song.mixer[1].effects.back().bypassed = true;
        const auto out = render (song, 0.0, 8.0);
        CHECK (onsets (out, 0, 0.001f, 0.05).size() == 1);
    }
    // Reverb: a decaying tail; bigger room + wetter = more tail energy; more damping = less high end.
    {
        auto tail = [&] (float size, float mix, float damping, double hz)
        {
            const auto song = fxSong (tmp, imp, "reverb", { { "size", size }, { "mix", mix }, { "damping", damping }, { "predelay", 0.0f }, { "lowCut", 20.0f } });
            const auto out = render (song, 0.0, 8.0);
            return std::pair { rms (out, 0, 0.3, 1.5), hz > 0 ? magnitudeAt (out, 0, hz, 0.3, 1.5) : 0.0 };
        };
        const auto small = tail (0.2f, 0.3f, 0.5f, 0), big = tail (0.9f, 0.8f, 0.5f, 0);
        note ("FX-02", "reverb tail rms small/dry dB", db (small.first));
        note ("FX-02", "reverb tail rms big/wet dB", db (big.first));
        CHECK (small.first > 1.0e-5);
        CHECK (big.first > small.first * 1.5);
        const auto song = fxSong (tmp, imp, "reverb", { { "size", 0.9f }, { "mix", 0.8f } });
        const auto out = render (song, 0.0, 8.0);
        CHECK (rms (out, 0, 0.3, 0.8) > rms (out, 0, 2.0, 2.5));   // decays
        // Damping: compare high/low band ratio.
        auto hiLo = [&] (float damping)
        {
            const auto s = fxSong (tmp, imp, "reverb", { { "size", 0.8f }, { "mix", 1.0f }, { "damping", damping }, { "lowCut", 20.0f } });
            const auto o2 = render (s, 0.0, 8.0);
            double hi = 0, lo = 0;
            for (double f = 4000; f <= 8000; f += 500) hi += magnitudeAt (o2, 0, f, 0.4, 1.4);
            for (double f = 300; f <= 700; f += 100) lo += magnitudeAt (o2, 0, f, 0.4, 1.4);
            return hi / std::max (lo, 1e-12);
        };
        const auto bright = hiLo (0.0f), dark = hiLo (1.0f);
        note ("FX-02", "reverb high/low ratio damping 0", bright);
        note ("FX-02", "reverb high/low ratio damping 1", dark);
        CHECK (dark < bright);
    }
}

TEST_CASE ("FX-03 EQ bands and low-pass filter", "[qa][fx]")
{
    TempDir tmp;
    // Equal-level tone bank 100, 500, 2000, 8000 Hz.
    juce::AudioBuffer<float> bank (2, static_cast<int> (2.0 * rate));
    for (int i = 0; i < bank.getNumSamples(); ++i)
    {
        float s = 0;
        for (const double f : { 100.0, 500.0, 2000.0, 8000.0 })
            s += 0.05f * static_cast<float> (std::sin (2 * pi * f * i / rate));
        bank.setSample (0, i, s);
        bank.setSample (1, i, s);
    }
    auto level = [&] (const model::Project& song, double hz) { return db (magnitudeAt (render (song, 0.0, 4.0), 0, hz, 0.5, 1.5)); };
    const auto dry = fxSong (tmp, bank, "", {});
    struct Band { const char* param; const char* freqParam; float freq; double hz; };
    for (const auto& band : { Band { "lowGain", nullptr, 0, 100.0 }, Band { "midGain", "midFreq", 2000.0f, 2000.0 }, Band { "highGain", nullptr, 0, 8000.0 } })
        for (const float g : { 9.0f, -9.0f })
        {
            std::map<std::string, float> p { { band.param, g } };
            if (band.freqParam != nullptr)
                p[band.freqParam] = band.freq;
            const auto song = fxSong (tmp, bank, "eq", p);
            const auto change = level (song, band.hz) - level (dry, band.hz);
            note ("FX-03", std::string ("EQ ") + band.param + " " + std::to_string ((int) g) + " dB change at band", change);
            CHECK ((g > 0 ? change > 3.0 : change < -3.0));
        }
    // Low-pass: lowering the cutoff takes highs more than lows; opening it restores highs.
    const auto closed = fxSong (tmp, bank, "filter", { { "cutoff", 400.0f } });
    const auto open = fxSong (tmp, bank, "filter", { { "cutoff", 20000.0f } });
    note ("FX-03", "LPF 400 Hz: 8 kHz change dB", level (closed, 8000) - level (dry, 8000));
    note ("FX-03", "LPF 400 Hz: 100 Hz change dB", level (closed, 100) - level (dry, 100));
    CHECK (level (closed, 8000) - level (dry, 8000) < -30.0);
    CHECK (std::abs (level (closed, 100) - level (dry, 100)) < 1.0);
    CHECK (std::abs (level (open, 8000) - level (dry, 8000)) < 1.0);
}

TEST_CASE ("FX-04 Compression and pitch shift", "[qa][fx]")
{
    TempDir tmp;
    // Alternating quiet (-30 dBFS) and loud (-6 dBFS) bursts, 0.5 s each.
    juce::AudioBuffer<float> bursts (2, static_cast<int> (4.0 * rate));
    for (int i = 0; i < bursts.getNumSamples(); ++i)
    {
        const double t = i / rate;
        const float amp = static_cast<int> (t / 0.5) % 2 == 0 ? 0.0316f : 0.5f;
        bursts.setSample (0, i, amp * static_cast<float> (std::sin (2 * pi * 440 * t)));
        bursts.setSample (1, i, amp * static_cast<float> (std::sin (2 * pi * 440 * t)));
    }
    auto contrast = [&] (const model::Project& song)
    {
        const auto out = render (song, 0.0, 8.0);
        return db (rms (out, 0, 0.75, 0.95)) - db (rms (out, 0, 0.25, 0.45));   // loud minus quiet, steady parts
    };
    const auto dry = contrast (fxSong (tmp, bursts, "", {}));
    const auto comp = contrast (fxSong (tmp, bursts, "compressor", { { "threshold", -30.0f }, { "ratio", 8.0f }, { "knee", 0.0f } }));
    note ("FX-04", "level contrast dry dB", dry);
    note ("FX-04", "level contrast compressed dB", comp);
    CHECK (comp < dry - 10.0);
    // Attack: a slow attack lets more of the loud onset through.
    auto onsetOvershoot = [&] (float attackMs)
    {
        const auto out = render (fxSong (tmp, bursts, "compressor", { { "threshold", -30.0f }, { "ratio", 8.0f }, { "attack", attackMs }, { "knee", 0.0f } }), 0.0, 8.0);
        return db (rms (out, 0, 0.5, 0.52)) - db (rms (out, 0, 0.8, 0.95));
    };
    const auto fast = onsetOvershoot (0.1f), slow = onsetOvershoot (80.0f);
    note ("FX-04", "onset overshoot attack 0.1 ms dB", fast);
    note ("FX-04", "onset overshoot attack 80 ms dB", slow);
    CHECK (slow > fast + 1.0);

    // Pitch shift: 440 Hz at +12 and -12 semitones.
    const auto sine = tone (3.0, 440, 440);
    for (const float st : { 12.0f, -12.0f })
    {
        const auto out = render (fxSong (tmp, sine, "pitchShift", { { "semitones", st } }), 0.0, 6.0);
        const auto f = dominantHz (out, 0, 100, 1200, 0.5, 2.5);
        note ("FX-04", "pitch shift " + std::to_string ((int) st) + " st dominant Hz", f);
        CHECK (std::abs (f - 440.0 * std::pow (2.0, st / 12.0)) < 440.0 * std::pow (2.0, st / 12.0) * 0.02);
        // Still at its arrangement position: sound starts within the shifter window.
        const auto first = onsets (out, 0, 0.01f);
        REQUIRE_FALSE (first.empty());
        CHECK (first.front() < 0.15);
    }
}

TEST_CASE ("FX-05 Chorus and phaser follow their controls", "[qa][fx]")
{
    TempDir tmp;
    // Harmonic-rich chord: sawtooth-like sum.
    juce::AudioBuffer<float> chord (2, static_cast<int> (3.0 * rate));
    for (int i = 0; i < chord.getNumSamples(); ++i)
    {
        double s = 0;
        for (const double f0 : { 220.0, 277.18, 329.63 })
            for (int h = 1; h <= 12; ++h)
                s += 0.02 / h * std::sin (2 * pi * f0 * h * i / rate);
        chord.setSample (0, i, static_cast<float> (s));
        chord.setSample (1, i, static_cast<float> (s));
    }
    const auto dryOut = render (fxSong (tmp, chord, "", {}), 0.0, 6.0);
    auto difference = [&] (const juce::AudioBuffer<float>& a)
    {
        double d = 0;
        for (int i = static_cast<int> (0.5 * rate); i < static_cast<int> (2.5 * rate); ++i)
            d += std::pow (a.getSample (0, i) - dryOut.getSample (0, i), 2);
        return std::sqrt (d / (2.0 * rate));
    };
    for (const char* type : { "chorus", "phaser" })
    {
        // Modulation: how far the output moves from the same effect held still (depth 0).
        const auto still = render (fxSong (tmp, chord, type, { { "depth", 0.0f }, { "mix", 0.5f } }), 0.0, 6.0);
        auto moved = [&] (float depth, float rateHz)
        {
            const auto o = render (fxSong (tmp, chord, type, { { "depth", depth }, { "mix", 0.5f }, { "rate", rateHz } }), 0.0, 6.0);
            double d = 0;
            for (int i = static_cast<int> (0.5 * rate); i < static_cast<int> (2.5 * rate); ++i)
                d += std::pow (o.getSample (0, i) - still.getSample (0, i), 2);
            return std::sqrt (d / (2.0 * rate));
        };
        const auto shallow = moved (0.2f, 1.0f), deep = moved (1.0f, 1.0f);
        // Rate: the level envelope of the wet signal changes faster at a higher rate.
        note ("FX-05", std::string (type) + " movement vs depth 0, rate 0.2 Hz", moved (1.0f, 0.2f));
        note ("FX-05", std::string (type) + " movement vs depth 0, rate 4 Hz", moved (1.0f, 4.0f));
        auto bypassedSong = fxSong (tmp, chord, type, { { "depth", 1.0f }, { "mix", 0.5f } });
        bypassedSong.mixer[1].effects.back().bypassed = true;
        const auto bypass = difference (render (bypassedSong, 0.0, 6.0));
        const auto dryMix = difference (render (fxSong (tmp, chord, type, { { "depth", 1.0f }, { "mix", 0.0f } }), 0.0, 6.0));
        note ("FX-05", std::string (type) + " movement vs depth 0, depth 0.2", shallow);
        note ("FX-05", std::string (type) + " movement vs depth 0, depth 1.0", deep);
        note ("FX-05", std::string (type) + " change vs dry, bypassed", bypass);
        note ("FX-05", std::string (type) + " change vs dry, mix 0", dryMix);
        CHECK (deep > shallow);
        CHECK (bypass < 1.0e-6);
        CHECK (dryMix < 1.0e-3);
    }
    // Phaser feedback changes its character.
    const auto fb0 = difference (render (fxSong (tmp, chord, "phaser", { { "feedback", 0.0f } }), 0.0, 6.0));
    const auto fb9 = difference (render (fxSong (tmp, chord, "phaser", { { "feedback", 0.9f } }), 0.0, 6.0));
    note ("FX-05", "phaser change vs dry, feedback 0", fb0);
    note ("FX-05", "phaser change vs dry, feedback 0.9", fb9);
    CHECK (std::abs (fb9 - fb0) > 1.0e-3);
}

// =========================================================================================
// RTE · routing
// =========================================================================================

TEST_CASE ("RTE-01 Nested buses, direct outputs and None", "[qa][rte]")
{
    TempDir tmp;
    auto song = emptySong();
    int a = 0, b = 0;
    addAudio (song, "A", writeWav (tmp / "a.wav", tone (2.0, 300, 300, 0.2f)), 0.0, 4.0, &a);
    addAudio (song, "B", writeWav (tmp / "b.wav", tone (2.0, 700, 700, 0.2f)), 0.0, 4.0, &b);
    const int busA = model::routing::addBus (song, "Bus A"), busB = model::routing::addBus (song, "Bus B");
    song.mixer[(size_t) busA].volume = song.mixer[(size_t) busB].volume = 1.0f;
    REQUIRE (model::routing::setOutput (song, a, busA));
    REQUIRE (model::routing::setOutput (song, b, busA));
    REQUIRE (model::routing::setOutput (song, busA, busB));
    const auto before = render (song, 0.0, 4.0);
    song.mixer[(size_t) busA].volume = static_cast<float> (std::pow (10.0, -6.0 / 20.0));
    const auto after = render (song, 0.0, 4.0);
    const auto dA = db (magnitudeAt (after, 0, 300, 0.5, 1.5)) - db (magnitudeAt (before, 0, 300, 0.5, 1.5));
    const auto dB = db (magnitudeAt (after, 0, 700, 0.5, 1.5)) - db (magnitudeAt (before, 0, 700, 0.5, 1.5));
    note ("RTE-01", "Bus A -6 dB: source A change dB", dA);
    note ("RTE-01", "Bus A -6 dB: source B change dB", dB);
    CHECK (std::abs (dA + 6.0) < 0.2);
    CHECK (std::abs (dB + 6.0) < 0.2);

    // Direct to hardware pair 2: not in the master render. None: silent.
    REQUIRE (model::routing::setDirectOut (song, a, 2));
    const auto direct = render (song, 0.0, 4.0);
    note ("RTE-01", "source A in master render with direct out 2 (dB)", db (magnitudeAt (direct, 0, 300, 0.5, 1.5)));
    CHECK (magnitudeAt (direct, 0, 300, 0.5, 1.5) < 1.0e-4);
    CHECK (magnitudeAt (direct, 0, 700, 0.5, 1.5) > 0.01);
    REQUIRE (model::routing::setDirectOut (song, a, -1));
    CHECK (magnitudeAt (render (song, 0.0, 4.0), 0, 300, 0.5, 1.5) < 1.0e-4);
    REQUIRE (model::routing::setDirectOut (song, a, 0));
    REQUIRE (model::routing::setOutput (song, a, 0));
    const auto back = render (song, 0.0, 4.0);
    note ("RTE-01", "source A back on master (dB re original)", db (magnitudeAt (back, 0, 300, 0.5, 1.5)) - db (magnitudeAt (before, 0, 300, 0.5, 1.5)));
    CHECK (std::abs (db (magnitudeAt (back, 0, 300, 0.5, 1.5)) - db (magnitudeAt (before, 0, 300, 0.5, 1.5))) < 0.2);
}

TEST_CASE ("RTE-02 Aux levels, tap point, mute and polarity", "[qa][rte]")
{
    TempDir tmp;
    auto make = [&] (float sendDb, bool pre, float faderDb, bool muted, bool inverted, bool dryOn = true)
    {
        auto song = emptySong();
        int src = 0;
        addAudio (song, "Src", writeWav (tmp.dir.getChildFile (juce::Uuid().toString() + ".wav"), tone (2.0, 500, 500, 0.2f)), 0.0, 4.0, &src);
        const int ret = model::routing::addBus (song, "Return");
        song.mixer[(size_t) ret].volume = 1.0f;
        song.mixer[(size_t) src].volume = static_cast<float> (std::pow (10.0, faderDb / 20.0));
        REQUIRE (model::routing::addSend (song, src, ret, static_cast<float> (std::pow (10.0, sendDb / 20.0)), pre));
        song.mixer[(size_t) src].sends.back().muted = muted;
        song.mixer[(size_t) src].sends.back().inverted = inverted;
        if (! dryOn)
            REQUIRE (model::routing::setDirectOut (song, src, -1));
        return std::pair { song, ret };
    };
    auto returnLevel = [&] (const std::pair<model::Project, int>& s)
    {
        auto song = s.first;
        REQUIRE (model::routing::setDirectOut (song, 1, -1));   // the source's own output silent: hear the return alone
        return db (magnitudeAt (render (song, 0.0, 4.0), 0, 500, 0.5, 1.5));
    };
    const auto ref = returnLevel (make (0.0f, false, 0.0f, false, false));
    for (const float s : { -60.0f, -6.0f, 6.0f })
    {
        const auto l = returnLevel (make (s, false, 0.0f, false, false)) - ref;
        note ("RTE-02", "send " + std::to_string ((int) s) + " dB: return change dB", l);
        CHECK (std::abs (l - s) < 0.3);
    }
    const auto post = returnLevel (make (0.0f, false, -12.0f, false, false)) - ref;
    const auto pre = returnLevel (make (0.0f, true, -12.0f, false, false)) - ref;
    note ("RTE-02", "fader -12 dB: post-fader return change dB", post);
    note ("RTE-02", "fader -12 dB: pre-fader return change dB", pre);
    CHECK (std::abs (post + 12.0) < 0.3);
    CHECK (std::abs (pre) < 0.3);
    // Send mute leaves the dry path.
    {
        auto s = make (0.0f, false, 0.0f, true, false);
        const auto out = render (s.first, 0.0, 4.0);
        auto dryOnly = make (-200.0f, false, 0.0f, false, false);
        dryOnly.first.mixer[1].sends.clear();
        const auto dryOut = render (dryOnly.first, 0.0, 4.0);
        CHECK (std::abs (db (magnitudeAt (out, 0, 500, 0.5, 1.5)) - db (magnitudeAt (dryOut, 0, 500, 0.5, 1.5))) < 0.2);
    }
    // Polarity: inverted unity send cancels the aligned unity dry path.
    {
        const auto normal = render (make (0.0f, false, 0.0f, false, false).first, 0.0, 4.0);
        const auto flipped = render (make (0.0f, false, 0.0f, false, true).first, 0.0, 4.0);
        note ("RTE-02", "dry + normal return dB", db (rms (normal, 0, 0.5, 1.5)));
        note ("RTE-02", "dry + inverted return dB", db (rms (flipped, 0, 0.5, 1.5)));
        CHECK (rms (flipped, 0, 0.5, 1.5) < rms (normal, 0, 0.5, 1.5) * 0.01);
    }
}

TEST_CASE ("RTE-04 Effects buses and batch routes", "[qa][rte]")
{
    TempDir tmp;
    for (const char* type : { "reverb", "delay", "chorus", "phaser" })
    {
        auto song = emptySong();
        const int bus = model::routing::addEffectsBus (song, type, type);
        REQUIRE (bus > 0);
        REQUIRE (song.mixer[(size_t) bus].effects.size() == 1);
        CHECK (song.mixer[(size_t) bus].effects[0].type == type);
        CHECK (song.mixer[(size_t) bus].effects[0].params.at ("mix") == 1.0f);
        note ("RTE-04", std::string (type) + " bus name: " + song.mixer[(size_t) bus].name, song.mixer[(size_t) bus].effects[0].params.at ("mix"));
    }
    auto song = emptySong();
    int t1 = 0, t2 = 0, t3 = 0;
    addAudio (song, "1", writeWav (tmp / "1.wav", tone (1.0, 300, 300)), 0, 2, &t1);
    addAudio (song, "2", writeWav (tmp / "2.wav", tone (1.0, 400, 400)), 0, 2, &t2);
    addAudio (song, "3", writeWav (tmp / "3.wav", tone (1.0, 500, 500)), 0, 2, &t3);
    auto grouped = song;
    const int group = model::routing::routeToNewGroup (grouped, { t1, t2 });
    REQUIRE (group > 0);
    CHECK (grouped.mixer[(size_t) t1].output == group);
    CHECK (grouped.mixer[(size_t) t2].output == group);
    CHECK (grouped.mixer[(size_t) t3].output == 0);
    auto sent = song;
    const int fxBus = model::routing::addEffectsBus (sent, "reverb", "Reverb");
    CHECK (model::routing::sendAll (sent, { t1, t2 }, fxBus, 0.5f) == 2);
    CHECK (sent.mixer[(size_t) t1].output == 0);   // dry outputs kept
    CHECK (sent.mixer[(size_t) t2].output == 0);
    CHECK (sent.mixer[(size_t) t1].sends.size() == 1);
    CHECK (sent.mixer[(size_t) t3].sends.empty());
}

TEST_CASE ("RTE-06 Sidechain ducking and feedback rejection", "[qa][rte]")
{
    TempDir tmp;
    auto song = emptySong();
    int bass = 0, kick = 0;
    addAudio (song, "Bass", writeWav (tmp / "bass.wav", tone (4.0, 80, 80, 0.3f)), 0.0, 8.0, &bass);
    // Kick pulses: 60 ms bursts of 1 kHz each half second (easy to tell from the bass).
    juce::AudioBuffer<float> pulses (2, static_cast<int> (4.0 * rate));
    pulses.clear();
    for (int k = 0; k < 8; ++k)
        for (int i = 0; i < static_cast<int> (0.06 * rate); ++i)
        {
            const auto s = 0.5f * static_cast<float> (std::sin (2 * pi * 1000 * i / rate));
            pulses.setSample (0, static_cast<int> (k * 0.5 * rate) + i, s);
            pulses.setSample (1, static_cast<int> (k * 0.5 * rate) + i, s);
        }
    addAudio (song, "Kick", writeWav (tmp / "kick.wav", pulses), 0.0, 8.0, &kick);
    const auto comp = song.addEffect (bass, "compressor");
    REQUIRE (comp != model::invalidId);
    auto& c = song.mixer[(size_t) bass].effects.back();
    c.params["threshold"] = -40.0f;
    c.params["ratio"] = 10.0f;
    c.params["attack"] = 1.0f;
    c.params["release"] = 100.0f;
    const auto keyOff = render (song, 0.0, 8.0);
    REQUIRE (model::routing::setSidechain (song, bass, comp, kick));
    CHECK (song.mixer[(size_t) kick].output == 0);   // primary kick routing unchanged
    const auto keyOn = render (song, 0.0, 8.0);
    // Bass level just after a kick vs between kicks.
    auto ducking = [&] (const juce::AudioBuffer<float>& out)
    {
        return db (magnitudeAt (out, 0, 80, 1.01, 1.06)) - db (magnitudeAt (out, 0, 80, 1.3, 1.45));
    };
    note ("RTE-06", "bass level during kick vs between, key off dB", ducking (keyOff));
    note ("RTE-06", "bass level during kick vs between, key on dB", ducking (keyOn));
    CHECK (ducking (keyOn) < ducking (keyOff) - 6.0);

    // Feedback: A -> B, then B -> A by output or send is refused; a self send is refused.
    auto r = emptySong();
    const int busA = model::routing::addBus (r, "A"), busB = model::routing::addBus (r, "B");
    REQUIRE (model::routing::setOutput (r, busA, busB));
    CHECK_FALSE (model::routing::canOutputTo (r, busB, busA));
    CHECK_FALSE (model::routing::setOutput (r, busB, busA));
    CHECK_FALSE (model::routing::canSendTo (r, busB, busA));
    CHECK_FALSE (model::routing::addSend (r, busB, busA, 0.5f));
    CHECK_FALSE (model::routing::canSendTo (r, busA, busA));
    CHECK (r.mixer[(size_t) busA].output == busB);   // the valid route stays
}

// =========================================================================================
// MIX · levels and automation
// =========================================================================================

TEST_CASE ("MIX-01 Fader, pan, mono and mute/solo through the master", "[qa][mix]")
{
    TempDir tmp;
    auto song = emptySong();
    int a = 0, b = 0;
    addAudio (song, "A", writeWav (tmp / "a.wav", tone (2.0, 300, 300, 0.2f)), 0.0, 4.0, &a);
    addAudio (song, "B", writeWav (tmp / "b.wav", tone (2.0, 700, 900, 0.2f)), 0.0, 4.0, &b);
    const auto ref = render (song, 0.0, 4.0);
    song.mixer[(size_t) a].volume = static_cast<float> (std::pow (10.0, -6.0 / 20.0));
    const auto minus6 = render (song, 0.0, 4.0);
    const auto change = db (magnitudeAt (minus6, 0, 300, 0.5, 1.5)) - db (magnitudeAt (ref, 0, 300, 0.5, 1.5));
    note ("MIX-01", "fader -6 dB measured change dB", change);
    CHECK (std::abs (change + 6.0) < 0.2);
    song.mixer[(size_t) a].volume = 1.0f;
    song.mixer[(size_t) a].pan = -1.0f;
    const auto left = render (song, 0.0, 4.0);
    note ("MIX-01", "pan hard left: right channel 300 Hz dB", db (magnitudeAt (left, 1, 300, 0.5, 1.5)));
    CHECK (magnitudeAt (left, 1, 300, 0.5, 1.5) < 1.0e-3 * magnitudeAt (left, 0, 300, 0.5, 1.5));
    song.mixer[(size_t) a].pan = 1.0f;
    const auto right = render (song, 0.0, 4.0);
    CHECK (magnitudeAt (right, 0, 300, 0.5, 1.5) < 1.0e-3 * magnitudeAt (right, 1, 300, 0.5, 1.5));
    song.mixer[(size_t) a].pan = 0.0f;
    // Mono: B's 900 Hz right side appears on the left too.
    song.mixer[(size_t) b].mono = true;
    const auto mono = render (song, 0.0, 4.0);
    CHECK (magnitudeAt (mono, 0, 900, 0.5, 1.5) > 0.3 * magnitudeAt (mono, 1, 900, 0.5, 1.5));
    song.mixer[(size_t) b].mono = false;
    // Mute and solo.
    song.mixer[(size_t) b].muted = true;
    auto out = render (song, 0.0, 4.0);
    CHECK (magnitudeAt (out, 0, 700, 0.5, 1.5) < 1.0e-4);
    song.mixer[(size_t) b].muted = false;
    song.findTrack (song.tracks[0].id)->solo = true;
    out = render (song, 0.0, 4.0);
    CHECK (magnitudeAt (out, 0, 700, 0.5, 1.5) < 1.0e-4);
    CHECK (magnitudeAt (out, 0, 300, 0.5, 1.5) > 0.01);
    song.tracks[0].solo = false;
    // Master controls the combined output.
    song.mixer[0].volume = 0.5f;
    out = render (song, 0.0, 4.0);
    CHECK (std::abs (db (magnitudeAt (out, 0, 300, 0.5, 1.5)) - db (magnitudeAt (ref, 0, 300, 0.5, 1.5)) + 6.02) < 0.2);
}

TEST_CASE ("MIX-02 Automation curves render, and bypassing volume leaves pan moving", "[qa][mix]")
{
    TempDir tmp;
    auto song = emptySong();
    int ch = 0;
    addAudio (song, "T", writeWav (tmp / "t.wav", tone (8.0, 440, 440, 0.2f)), 0.0, 16.0, &ch);
    const auto vol = song.addAutomationLane (model::AutomationTarget::volume, ch);
    const auto pan = song.addAutomationLane (model::AutomationTarget::pan, ch);
    REQUIRE (vol != model::invalidId);
    REQUIRE (pan != model::invalidId);
    auto* v = song.findLane (vol);
    v->setPoint ({ 0.0, 1.0f, 0.0f });
    v->setPoint ({ 8.0, 0.25f, 0.6f });   // bent segment after it
    v->setPoint ({ 16.0, 1.0f, 0.0f });
    auto* p = song.findLane (pan);
    for (int i = 0; i <= 16; ++i)
        p->setPoint ({ static_cast<double> (i), i % 2 == 0 ? -1.0f : 1.0f, 0.0f });   // freehand-like zigzag

    const auto a = render (song, 0.0, 16.0), b = render (song, 0.0, 16.0);
    // Volume dips in the middle (beat 8 = 4 s).
    const auto mid = rms (a, 0, 3.95, 4.05) + rms (a, 1, 3.95, 4.05), start = rms (a, 0, 0.0, 0.1) + rms (a, 1, 0.0, 0.1);
    note ("MIX-02", "level at beat 8 vs start dB", db (mid) - db (start));
    CHECK (db (mid) - db (start) < -9.0);
    // Pan moves: left heavier at beat 0, right heavier at beat 1.
    CHECK (rms (a, 0, 0.0, 0.05) > 3 * rms (a, 1, 0.0, 0.05));
    CHECK (rms (a, 1, 0.48, 0.52) > 3 * rms (a, 0, 0.48, 0.52));
    // Repeatable.
    float diff = 0;
    for (int i = 0; i < a.getNumSamples(); ++i)
        diff = std::max (diff, std::abs (a.getSample (0, i) - b.getSample (0, i)));
    CHECK (diff == 0.0f);
    // Bypass volume only.
    song.findLane (vol)->enabled = false;
    const auto c = render (song, 0.0, 16.0);
    const auto midOff = rms (c, 0, 3.95, 4.05) + rms (c, 1, 3.95, 4.05);
    note ("MIX-02", "level at beat 8 vs start with volume lane off dB", db (midOff) - db (rms (c, 0, 0.0, 0.1) + rms (c, 1, 0.0, 0.1)));
    CHECK (std::abs (db (midOff) - db (rms (c, 0, 0.0, 0.1) + rms (c, 1, 0.0, 0.1))) < 1.0);
    CHECK (rms (c, 1, 0.48, 0.52) > 3 * rms (c, 0, 0.48, 0.52));   // pan still moves

    // Saved and reopened, both lanes keep their points.
    const auto file = tmp / "auto.mssong";
    REQUIRE (app::saveProject (song, file).ok());
    model::Project back;
    REQUIRE (app::loadProject (file, back).ok());
    REQUIRE (back.automation.size() == 2);
    CHECK (back.automation[0].points.size() + back.automation[1].points.size() == 3 + 17);
    for (const auto& lane : back.automation)
        if (lane.target == model::AutomationTarget::volume)
            CHECK_FALSE (lane.enabled);
}

TEST_CASE ("MIX-04 Built-in effect parameter automation sweeps its band", "[qa][mix]")
{
    TempDir tmp;
    auto song = emptySong();
    int ch = 0;
    // Tones at 200 Hz and 6 kHz together.
    juce::AudioBuffer<float> two (2, static_cast<int> (8.0 * rate));
    for (int i = 0; i < two.getNumSamples(); ++i)
    {
        const auto s = 0.1f * static_cast<float> (std::sin (2 * pi * 200 * i / rate) + std::sin (2 * pi * 6000 * i / rate));
        two.setSample (0, i, s);
        two.setSample (1, i, s);
    }
    addAudio (song, "T", writeWav (tmp / "t.wav", two), 0.0, 16.0, &ch);
    const auto fx = song.addEffect (ch, "filter");
    const auto lane = song.addAutomationLane (model::AutomationTarget::effectParam, ch, fx, "cutoff");
    REQUIRE (lane != model::invalidId);
    song.findLane (lane)->setPoint ({ 0.0, 300.0f, 0.0f });
    song.findLane (lane)->setPoint ({ 16.0, 20000.0f, 0.0f });
    const auto out = render (song, 0.0, 16.0);
    const auto early = db (magnitudeAt (out, 0, 6000, 0.2, 0.7)), late = db (magnitudeAt (out, 0, 6000, 7.2, 7.7));
    note ("MIX-04", "6 kHz level early in low-to-high cutoff sweep dB", early);
    note ("MIX-04", "6 kHz level late in sweep dB", late);
    CHECK (late > early + 20.0);
    song.findLane (lane)->enabled = false;   // lane bypass: the knob's own value (open) holds
    const auto off = render (song, 0.0, 16.0);
    CHECK (std::abs (db (magnitudeAt (off, 0, 6000, 0.2, 0.7)) - late) < 3.0);
    song.findLane (lane)->enabled = true;
    song.mixer[(size_t) ch].effects.back().bypassed = true;   // insert bypass
    const auto byp = render (song, 0.0, 16.0);
    CHECK (std::abs (db (magnitudeAt (byp, 0, 6000, 0.2, 0.7)) - late) < 3.0);
}

TEST_CASE ("MIX-05 Live loudness meter readings, target independence and reset", "[qa][mix]")
{
    // 30 s programme measured with the app's meter; the QA script compares it with FFmpeg's ebur128.
    TempDir tmp;
    juce::AudioBuffer<float> prog (2, static_cast<int> (30.0 * rate));
    for (int i = 0; i < prog.getNumSamples(); ++i)
    {
        const double t = i / rate;
        const float amp = t > 20.0 ? 0.6f : 0.15f;   // a loud section at the end
        prog.setSample (0, i, amp * static_cast<float> (std::sin (2 * pi * 1000 * t)));
        prog.setSample (1, i, amp * static_cast<float> (std::sin (2 * pi * 1000 * t)));
    }
    dsp::LoudnessMeter meter;
    meter.prepare (rate);
    meter.process (prog.getReadPointer (0), prog.getReadPointer (1), prog.getNumSamples());
    const auto r = meter.reading();
    note ("MIX-05", "app meter integrated LUFS", r.integrated);
    note ("MIX-05", "app meter short-term LUFS (last 3 s)", r.shortTerm);
    note ("MIX-05", "app meter momentary LUFS", r.momentary);
    note ("MIX-05", "app meter LRA LU", r.range);
    note ("MIX-05", "app meter true peak dBTP", r.truePeakDb);
    writeWav (tmp / "x.wav", prog);
    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("MS_QA_OUT", {}); dir.isNotEmpty())
        (tmp / "x.wav").copyFileTo (juce::File (dir).getChildFile ("MIX-05-programme.wav"));
    // 1 kHz stereo sine at 0.15 peak: -22.5 dBFS RMS per channel -> about -19.5 LUFS for two channels.
    meter.requestReset();   // the panel's Reset button
    juce::AudioBuffer<float> hush (2, 4800);
    hush.clear();
    meter.process (hush.getReadPointer (0), hush.getReadPointer (1), hush.getNumSamples());
    const auto fresh = meter.reading();
    CHECK (fresh.integrated <= dsp::LoudnessReading::silence);
    CHECK (fresh.truePeakDb <= -119.0f);
}

// =========================================================================================
// ARR · timeline maths, loops and fades; tempo map
// =========================================================================================

TEST_CASE ("ARR-06 Looping clips repeat on time; plain trims stop at the file end; fades follow shapes", "[qa][arr]")
{
    TempDir tmp;
    // One-beat loop with one cue at its start (0.5 s at 120 BPM).
    juce::AudioBuffer<float> loop (2, static_cast<int> (0.5 * rate));
    loop.clear();
    for (int i = 0; i < 480; ++i)
        loop.setSample (0, i, 0.5f), loop.setSample (1, i, 0.5f);
    const auto file = writeWav (tmp / "loop.wav", loop);
    const auto hashBefore = file.hashCode64();

    auto song = emptySong();
    const auto t = addAudio (song, "Loop", file, 0.0, 3.0);
    song.findTrack (t)->clips[0].loop = true;
    auto out = render (song, 0.0, 4.0);
    const auto hits = onsets (out, 0, 0.1f, 0.1);
    note ("ARR-06", "looped clip over 3 iterations: cue count", static_cast<double> (hits.size()));
    for (const auto h : hits)
        note ("ARR-06", "looped clip cue at s", h);
    REQUIRE (hits.size() == 3);
    CHECK (std::abs (hits[1] - 0.5) < 0.0005);
    CHECK (std::abs (hits[2] - 1.0) < 0.0005);

    // Not looping, trimmed past the file: one cue, then silence.
    song.findTrack (t)->clips[0].loop = false;
    out = render (song, 0.0, 4.0);
    CHECK (onsets (out, 0, 0.1f, 0.1).size() == 1);
    CHECK (peak (out, 0.6, 1.5) == 0.0);

    // Fades on a sustained tone follow their shape.
    auto fadeSong = emptySong();
    const auto ft = addAudio (fadeSong, "Tone", writeWav (tmp / "tone.wav", tone (2.0, 440, 440, 0.5f)), 0.0, 4.0);
    auto& clip = fadeSong.findTrack (ft)->clips[0];
    clip.fadeInBeats = 2.0;   // 1 s
    for (const auto shape : { model::FadeShape::linear, model::FadeShape::fast, model::FadeShape::slow, model::FadeShape::sCurve })
    {
        fadeSong.findTrack (ft)->clips[0].fadeInShape = shape;
        const auto f = render (fadeSong, 0.0, 4.0);
        const auto halfway = rms (f, 0, 0.49, 0.51) / rms (f, 0, 1.5, 1.6);
        note ("ARR-06", std::string ("fade-in gain at halfway, ") + model::fadeShapeName (shape), halfway);
        CHECK (std::abs (halfway - model::fadeCurve (shape, 0.5)) < 0.03);
    }

    // Overlap: crossfade on vs off changes the transition.
    auto x = emptySong();
    const auto xt = x.addTrack ("X", model::TrackKind::audio);
    x.findTrack (xt)->mixerChannel = addChannel (x, "X");
    x.addAudioClip (xt, writeWav (tmp / "a.wav", tone (2.0, 300, 300, 0.4f)).getFullPathName().toStdString(), 0.0, 4.0);
    x.addAudioClip (xt, writeWav (tmp / "b.wav", tone (2.0, 600, 600, 0.4f)).getFullPathName().toStdString(), 3.0, 4.0);
    const auto withX = render (x, 0.0, 7.0);
    for (auto& c : x.findTrack (xt)->clips)
        c.crossfade = false;
    const auto withoutX = render (x, 0.0, 7.0);
    float d = 0;
    for (int i = static_cast<int> (1.4 * rate); i < static_cast<int> (2.1 * rate); ++i)
        d = std::max (d, std::abs (withX.getSample (0, i) - withoutX.getSample (0, i)));
    note ("ARR-06", "max difference in overlap, crossfade on vs off", d);
    CHECK (d > 0.01f);
    CHECK (file.hashCode64() == hashBefore);   // source PCM untouched
}

TEST_CASE ("ARR-09 Tempo map: clicks 0.5 s apart before a 60 BPM point, 1 s after", "[qa][arr]")
{
    TempDir tmp;
    auto song = emptySong();
    const auto inst = song.addInstrument ("Hat", model::InstrumentKind::hat);
    song.findInstrument (inst)->mixerChannel = 0;
    const auto pat = song.addPattern ("Quarters");
    song.findPattern (pat)->lengthSteps = 64;   // four bars
    for (int s = 0; s < 64; s += 4)
        song.toggleStep (pat, inst, s);
    const auto tr = song.addTrack ("Clicks", model::TrackKind::midi);
    song.addPatternClip (tr, pat, 0.0);
    REQUIRE (song.setTempoPoint (8.0, 60.0));   // bar 3
    const auto m = song.addMarker (4.0, "Two");
    song.moveMarker (m, 5.0);

    const auto file = tmp / "tempo.mssong";
    REQUIRE (app::saveProject (song, file).ok());
    model::Project back;
    REQUIRE (app::loadProject (file, back).ok());
    REQUIRE (back.tempoPoints.size() == 1);
    CHECK (back.tempoPoints[0].beat == 8.0);
    CHECK (back.tempoPoints[0].bpm == 60.0);
    REQUIRE (back.markers.size() == 1);
    CHECK (back.markers[0].beat == 5.0);
    CHECK (back.markers[0].name == "Two");

    const auto out = render (back, 0.0, 16.0);
    const auto hits = onsets (out, 0, 0.02f, 0.2);
    for (const auto h : hits)
        note ("ARR-09", "click at s", h);
    REQUIRE (hits.size() == 16);
    for (size_t i = 1; i < hits.size(); ++i)
    {
        const auto expected = i <= 8 ? 0.5 : 1.0;
        CHECK (std::abs ((hits[i] - hits[i - 1]) - expected) < 0.002);
    }
    note ("ARR-09", "interval before tempo point s", hits[1] - hits[0]);
    note ("ARR-09", "interval after tempo point s", hits[10] - hits[9]);
    back.removeTempoPoint (0);
    const auto uniform = onsets (render (back, 0.0, 16.0), 0, 0.02f, 0.2);
    REQUIRE (uniform.size() == 16);
    CHECK (std::abs ((uniform[15] - uniform[0]) - 7.5) < 0.005);
}

// =========================================================================================
// WAV · audio editor (edits write new files; the source is never changed)
// =========================================================================================

namespace
{
    juce::AudioBuffer<float> waveformFixture()
    {
        auto w = tone (8.0, 440, 880, 0.3f);
        for (int i = 0; i < 200; ++i)   // unique transient at 1.5 s
            w.setSample (0, static_cast<int> (1.5 * rate) + i, 0.9f), w.setSample (1, static_cast<int> (1.5 * rate) + i, -0.9f);
        return w;
    }

    juce::AudioBuffer<float> edit (const juce::AudioBuffer<float>& src, app::AudioEditRequest r)
    {
        return app::applyAudioEdit (src, rate, r);
    }

    bool same (const juce::AudioBuffer<float>& a, int aFrom, const juce::AudioBuffer<float>& b, int bFrom, int n)
    {
        for (int c = 0; c < std::min (a.getNumChannels(), b.getNumChannels()); ++c)
            for (int i = 0; i < n; ++i)
                if (a.getSample (c, aFrom + i) != b.getSample (c, bFrom + i))
                    return false;
        return true;
    }
}

TEST_CASE ("WAV-02 Clipboard and insert silence frame counts", "[qa][wav]")
{
    const auto w = waveformFixture();
    const int n = w.getNumSamples();
    app::AudioClipboard clip;
    clip.audio = app::extractRange (w, 48000, 96000);
    clip.sampleRate = rate;
    CHECK (clip.audio.getNumSamples() == 48000);

    app::AudioEditRequest paste;
    paste.op = app::AudioEdit::paste;
    paste.fromSeconds = paste.toSeconds = 8.0;   // a point edit, as the editor sends it
    paste.insertion = &clip;
    const auto pasted = edit (w, paste);
    note ("WAV-02", "paste 1 s at end: frames added", pasted.getNumSamples() - n);
    CHECK (pasted.getNumSamples() == n + 48000);
    CHECK (same (pasted, n, w, 48000, 48000));

    app::AudioEditRequest del;
    del.op = app::AudioEdit::remove;
    del.fromSeconds = 1.0;
    del.toSeconds = 2.0;
    const auto deleted = edit (w, del);
    note ("WAV-02", "delete 1 s: frames removed", n - deleted.getNumSamples());
    CHECK (deleted.getNumSamples() == n - 48000);
    CHECK (same (deleted, 0, w, 0, 48000));
    CHECK (same (deleted, 48000, w, 96000, n - 96000));

    app::AudioEditRequest ins;
    ins.op = app::AudioEdit::insertSilence;
    ins.fromSeconds = ins.toSeconds = 1.0;
    ins.insertSeconds = 0.5;
    const auto inserted = edit (w, ins);
    note ("WAV-02", "insert 0.5 s silence: frames added", inserted.getNumSamples() - n);
    CHECK (inserted.getNumSamples() == n + 24000);
    CHECK (peak (inserted, 1.0, 1.5) == 0.0);
    CHECK (same (inserted, 72000, w, 48000, n - 48000));
}

TEST_CASE ("WAV-03 Selection processing keeps length and leaves the outside untouched", "[qa][wav]")
{
    const auto w = waveformFixture();
    const int a = static_cast<int> (1.0 * rate), z = static_cast<int> (2.0 * rate);
    auto check = [&] (app::AudioEdit op, float gainDb = 0.0f)
    {
        app::AudioEditRequest r;
        r.op = op;
        r.fromSeconds = 1.0;
        r.toSeconds = 2.0;
        r.gainDb = gainDb;
        r.normalizeDb = -1.0f;
        r.curve = app::FadeCurve::linear;
        const auto out = edit (w, r);
        CHECK (out.getNumSamples() == w.getNumSamples());
        CHECK (same (out, 0, w, 0, a));
        CHECK (same (out, z, w, z, w.getNumSamples() - z));
        return out;
    };
    CHECK (peak (check (app::AudioEdit::silence), 1.0, 2.0) == 0.0);
    const auto fin = check (app::AudioEdit::fadeIn);
    CHECK (rms (fin, 0, 1.0, 1.1) < rms (fin, 0, 1.85, 1.95));
    const auto fout = check (app::AudioEdit::fadeOut);
    CHECK (rms (fout, 0, 1.0, 1.1) > rms (fout, 0, 1.85, 1.95));
    const auto norm = check (app::AudioEdit::normalize);
    note ("WAV-03", "normalize to -1 dBFS: region peak dBFS", db (peak (norm, 1.0, 2.0)));
    CHECK (std::abs (db (peak (norm, 1.0, 2.0)) + 1.0) < 0.05);
    const auto rev = check (app::AudioEdit::reverse);
    // The transient at 1.5 s..1.5042 s moves to 1.4958..1.5 s.
    CHECK (rev.getSample (0, static_cast<int> (1.5 * rate) - 100) == 0.9f);
    const auto gain = check (app::AudioEdit::gain, -6.0f);
    note ("WAV-03", "gain -6 dB: region rms change dB", db (rms (gain, 0, 1.6, 1.9)) - db (rms (w, 0, 1.6, 1.9)));
    CHECK (std::abs (db (rms (gain, 0, 1.6, 1.9)) - db (rms (w, 0, 1.6, 1.9)) + 6.0) < 0.05);
}

TEST_CASE ("WAV-04 Swap, mono, DC removal and crossfade at a point", "[qa][wav]")
{
    auto w = tone (4.0, 440, 880, 0.3f);
    app::AudioEditRequest r;
    r.fromSeconds = 0.0;
    r.toSeconds = 4.0;
    r.op = app::AudioEdit::swapChannels;
    const auto swapped = edit (w, r);
    CHECK (std::abs (dominantHz (swapped, 0, 200, 1200, 1.0, 2.0) - 880) < 3);
    CHECK (std::abs (dominantHz (swapped, 1, 200, 1200, 1.0, 2.0) - 440) < 3);
    r.op = app::AudioEdit::mixToMono;
    const auto mono = edit (w, r);
    CHECK (magnitudeAt (mono, 0, 880, 1.0, 2.0) > 0.1);
    CHECK (magnitudeAt (mono, 1, 440, 1.0, 2.0) > 0.1);

    auto biased = w;
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < biased.getNumSamples(); ++i)
            biased.setSample (c, i, biased.getSample (c, i) + 0.05f);
    auto mean = [] (const juce::AudioBuffer<float>& b, double from, double to)
    {
        double s = 0;
        for (int i = static_cast<int> (from * rate); i < static_cast<int> (to * rate); ++i)
            s += b.getSample (0, i);
        return s / ((to - from) * rate);
    };
    r.op = app::AudioEdit::removeDc;
    r.fromSeconds = 1.0;
    r.toSeconds = 3.0;
    const auto unbiased = edit (biased, r);
    note ("WAV-04", "DC mean before", mean (biased, 1.0, 3.0));
    note ("WAV-04", "DC mean after", mean (unbiased, 1.0, 3.0));
    CHECK (std::abs (mean (unbiased, 1.0, 3.0)) < 0.001);

    // Abrupt join: first half 0.3, second half -0.3 (a step).
    juce::AudioBuffer<float> step (2, static_cast<int> (rate));
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < step.getNumSamples(); ++i)
            step.setSample (c, i, i < 24000 ? 0.3f : -0.3f);
    r.op = app::AudioEdit::crossfadeAt;
    r.fromSeconds = r.toSeconds = 0.5;
    r.crossfadeSeconds = 0.01;
    const auto smooth = edit (step, r);
    float before = 0, after = 0;
    for (int i = 1; i < step.getNumSamples(); ++i)
    {
        before = std::max (before, std::abs (step.getSample (0, i) - step.getSample (0, i - 1)));
        after = std::max (after, std::abs (smooth.getSample (0, i) - smooth.getSample (0, i - 1)));
    }
    note ("WAV-04", "largest sample-to-sample jump before crossfade", before);
    note ("WAV-04", "largest sample-to-sample jump after crossfade", after);
    CHECK (after < before * 0.1f);
}

TEST_CASE ("WAV-01 WAV-05 Clip edits write new files; bake, reverse and tempo match", "[qa][wav]")
{
    TempDir tmp;
    const auto src = writeWav (tmp / "W.wav", waveformFixture());
    const auto hash = src.hashCode64();
    auto song = emptySong();
    const auto t = addAudio (song, "W", src, 0.0, 16.0);
    auto clip = song.findTrack (t)->clips[0];
    const auto original = clip;

    // Silence on the clip writes a new file; the original file keeps its PCM.
    app::AudioEditRequest r;
    r.op = app::AudioEdit::silence;
    r.fromSeconds = 1.0;
    r.toSeconds = 2.0;
    juce::File written;
    REQUIRE (app::editAudioClip (clip, song.bpm, r, tmp.dir, &written).ok());
    CHECK (written.existsAsFile());
    CHECK (clip.audioFile == written.getFullPathName().toStdString());
    CHECK (src.hashCode64() == hash);
    note ("WAV-01", "source hash unchanged after silence edit", src.hashCode64() == hash ? 1 : 0);
    // Undo = the old clip; it plays the untouched source again (decoded sample compare).
    juce::AudioBuffer<float> a, b;
    double sa = 0, sb = 0;
    REQUIRE (app::readAudioFile (juce::File (original.audioFile), a, sa).ok());
    REQUIRE (app::readAudioFile (src, b, sb).ok());
    CHECK (same (a, 0, b, 0, a.getNumSamples()));

    // WAV-05: clip gain +6 dB is heard before baking, and the source is unchanged.
    auto g = original;
    g.gain = 2.0f;
    auto gs = emptySong();
    const auto gt = gs.addTrack ("G", model::TrackKind::audio);
    gs.findTrack (gt)->mixerChannel = addChannel (gs, "G");
    gs.findTrack (gt)->clips.push_back (g);
    const auto heard = render (gs, 0.0, 4.0);
    note ("WAV-05", "clip gain +6 dB heard level change dB", db (rms (heard, 0, 0.2, 0.8)) - db (rms (b, 0, 0.2, 0.8)));
    CHECK (std::abs (db (rms (heard, 0, 0.2, 0.8)) - db (rms (b, 0, 0.2, 0.8)) - 6.02) < 0.2);
    REQUIRE (app::bakeClip (gs.findTrack (gt)->clips[0], gs.bpm, app::BakeWhat::gain, tmp.dir).ok());
    CHECK (gs.findTrack (gt)->clips[0].gain == 1.0f);   // reset, so it is not applied twice
    const auto baked = render (gs, 0.0, 4.0);
    note ("WAV-05", "after bake level change vs source dB", db (rms (baked, 0, 0.2, 0.8)) - db (rms (b, 0, 0.2, 0.8)));
    CHECK (std::abs (db (rms (baked, 0, 0.2, 0.8)) - db (rms (heard, 0, 0.2, 0.8))) < 0.1);
    CHECK (src.hashCode64() == hash);

    // Tempo match: a 120 BPM loop of quarter cues fitted to a 100 BPM song keeps beat spacing.
    auto beats = tmp / "beats.wav";
    writeWav (beats, timingFixture());
    auto ts = emptySong();
    ts.bpm = 100.0;
    const auto tt = ts.addTrack ("Loop", model::TrackKind::audio);
    ts.findTrack (tt)->mixerChannel = addChannel (ts, "Loop");
    ts.addAudioClip (tt, beats.getFullPathName().toStdString(), 0.0, 16.0);
    auto& tc = ts.findTrack (tt)->clips[0];
    model::enableTempoMatch (tc, 120.0);
    REQUIRE (app::fitClipTempo (tc, ts.bpm, tmp.dir).ok());
    const auto fitted = render (ts, 0.0, 16.0);
    const auto hits = onsets (fitted, 0, 0.02f, 0.2);
    REQUIRE (hits.size() >= 8);
    note ("WAV-05", "tempo-matched beat spacing at 100 BPM s", hits[2] - hits[1]);
    CHECK (std::abs ((hits[2] - hits[1]) - 0.6) < 0.01);
    // Pitch kept: the downbeat cue's main frequency is still about 1760 Hz.
    const auto pitch = dominantHz (fitted, 0, 1000, 2500, hits[0] + 0.002, hits[0] + 0.025);
    note ("WAV-05", "tempo-matched downbeat cue pitch Hz", pitch);
    CHECK (std::abs (pitch - 1760.0) < 60.0);
}

// =========================================================================================
// MID · notes, MIDI files and the General MIDI set
// =========================================================================================

TEST_CASE ("MID-01 MIDI file import, type 0 and type 1", "[qa][mid]")
{
    TempDir tmp;
    // M: pitches 60 64 67 72 on channel 1 at quarters, velocities 40 64 96 112, 0.5 beat each;
    // percussion 36 38 42 on channel 10 in bar 2; a program change and sustain.
    auto build = [] (bool type1)
    {
        juce::MidiFile file;
        file.setTicksPerQuarterNote (480);
        juce::MidiMessageSequence conductor, melody, drums;
        conductor.addEvent (juce::MidiMessage::tempoMetaEvent (500000), 0);
        melody.addEvent (juce::MidiMessage::programChange (1, 33), 0);
        melody.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 0);
        const int keys[] = { 60, 64, 67, 72 };
        const juce::uint8 vels[] = { 40, 64, 96, 112 };
        for (int i = 0; i < 4; ++i)
        {
            melody.addEvent (juce::MidiMessage::noteOn (1, keys[i], vels[i]), i * 480);
            melody.addEvent (juce::MidiMessage::noteOff (1, keys[i]), i * 480 + 240);
        }
        melody.addEvent (juce::MidiMessage::controllerEvent (1, 64, 0), 1900);
        const int perc[] = { 36, 38, 42 };
        for (int i = 0; i < 3; ++i)
        {
            drums.addEvent (juce::MidiMessage::noteOn (10, perc[i], (juce::uint8) 100), 1920 + i * 480);
            drums.addEvent (juce::MidiMessage::noteOff (10, perc[i]), 1920 + i * 480 + 120);
        }
        melody.updateMatchedPairs();
        drums.updateMatchedPairs();
        if (type1)
        {
            file.addTrack (conductor);
            file.addTrack (melody);
            file.addTrack (drums);
        }
        else
        {
            juce::MidiMessageSequence all;
            all.addSequence (conductor, 0);
            all.addSequence (melody, 0);
            all.addSequence (drums, 0);
            all.updateMatchedPairs();
            file.addTrack (all);
        }
        return file;
    };
    for (const bool type1 : { true, false })
        for (const char* ext : { ".mid", ".midi" })
        {
            const auto f = tmp.dir.getChildFile (juce::String (type1 ? "M1" : "M0") + ext);
            {
                juce::FileOutputStream out (f);
                REQUIRE (build (type1).writeTo (out, type1 ? 1 : 0));
            }
            model::Project song;
            app::MidiImportResult result;
            const auto ok = app::importMidiFile (f, song, 0.0, result, true);
            INFO (ok.message());
            REQUIRE (ok.ok());
            const auto label = std::string (type1 ? "type 1 " : "type 0 ") + ext;
            note ("MID-01", label + " notes imported", result.notes);
            note ("MID-01", label + " tracks", result.tracks);
            CHECK (result.notes == 7);
            // Melody notes: pitch, start, length, velocity.
            std::vector<model::Note> all;
            for (const auto& p : song.patterns)
                for (const auto& [inst, list] : p.notes)
                    for (const auto& n : list)
                        all.push_back (n);
            REQUIRE (all.size() == 7);
            std::sort (all.begin(), all.end(), [] (auto& x, auto& y) { return x.startBeat < y.startBeat || (x.startBeat == y.startBeat && x.key < y.key); });
            const int keys[] = { 60, 64, 67, 72, 36, 38, 42 };
            const double starts[] = { 0, 1, 2, 3, 4, 5, 6 };
            for (size_t i = 0; i < 7; ++i)
            {
                CHECK (all[i].key == keys[i]);
                CHECK (std::abs (all[i].startBeat - starts[i]) < 1e-6);
            }
            CHECK (std::abs (all[0].lengthBeats - 0.5) < 1e-6);
            CHECK (all[0].velocity < all[3].velocity);
            // Channel 10 became a drum kit, channel 1 took program 33.
            bool kit = false, bass = false;
            for (const auto& i : song.instruments)
            {
                kit = kit || (i.kind == model::InstrumentKind::soundfont && i.bank == 128);
                bass = bass || (i.kind == model::InstrumentKind::soundfont && i.bank == 0 && i.program == 33);
            }
            CHECK (kit);
            CHECK (bass);
        }
}

TEST_CASE ("MID-04 Transpose, reverse, legato and humanize", "[qa][mid]")
{
    auto phrase = [] ()
    {
        std::vector<model::Note> n;
        n.push_back ({ 1, 0.0, 0.5, 60, 0.5f });
        n.push_back ({ 2, 1.0, 0.25, 64, 0.6f });
        n.push_back ({ 3, 2.5, 0.5, 120, 0.7f });   // near the top
        n.push_back ({ 4, 3.0, 0.75, 3, 0.8f });    // near the bottom
        n.push_back ({ 5, 6.0, 1.0, 50, 0.5f });    // control, unselected
        return n;
    };
    const std::set<model::Id> sel { 1, 2, 3, 4 };
    auto up = phrase();
    const auto refused = model::notes::transpose (up, sel, 12);   // 120 + 12 would leave the MIDI range
    note ("MID-04", "transpose +12 with a note at 120: result (-1 = refused, nothing moved)", refused);
    CHECK (refused == -1);
    CHECK (up[0].key == 60);
    const std::set<model::Id> inRange { 1, 2, 4 };
    CHECK (model::notes::transpose (up, inRange, 12) == 3);
    CHECK (model::notes::transpose (up, inRange, 1) == 3);   // a semitone
    for (const auto& n : up)
    {
        CHECK (n.key >= 0);
        CHECK (n.key <= 127);
    }
    CHECK (up[0].key == 73);
    CHECK (up[0].lengthBeats == 0.5);
    CHECK (up[2].key == 120);   // not selected this time
    CHECK (up[4].key == 50);    // control note
    auto down = phrase();
    CHECK (model::notes::transpose (down, sel, -12) == -1);   // 3 - 12 would leave the range
    CHECK (down[3].key == 3);
    auto rev = phrase();
    model::notes::reverse (rev, sel);
    std::vector<int> order;
    for (const auto& n : rev)
        if (sel.count (n.id))
            order.push_back (n.key);
    std::vector<std::pair<double, int>> byTime;
    for (const auto& n : rev)
        if (sel.count (n.id))
            byTime.push_back ({ n.startBeat, n.key });
    std::sort (byTime.begin(), byTime.end());
    CHECK (byTime.front().second == 3);
    CHECK (byTime.back().second == 60);
    auto leg = phrase();
    model::notes::legato (leg, sel);
    CHECK (std::abs (leg[0].lengthBeats - 1.0) < 1e-9);
    CHECK (std::abs (leg[1].lengthBeats - 1.5) < 1e-9);
    auto hum = phrase();
    model::notes::humanize (hum, sel, 0.05, 0.1f, 1234);
    const auto orig = phrase();
    for (size_t i = 0; i < 4; ++i)
    {
        CHECK (std::abs (hum[i].startBeat - orig[i].startBeat) <= 0.05 + 1e-9);
        CHECK (std::abs (hum[i].velocity - orig[i].velocity) <= 0.1f + 1e-6f);
    }
    CHECK (hum[4].startBeat == orig[4].startBeat);
    CHECK (hum[4].velocity == orig[4].velocity);
}

TEST_CASE ("MID-07 Every General MIDI program and kit sounds", "[qa][mid][gm]")
{
   #ifndef MS_TEST_SOUNDFONT
    SKIP ("The General MIDI SoundFont was not downloaded in this build");
   #else
    engine::setDefaultSoundFont (MS_TEST_SOUNDFONT);
    auto play = [] (int bank, int program, int key)
    {
        auto song = emptySong();
        const auto inst = song.addInstrument ("GM", model::InstrumentKind::soundfont);
        song.findInstrument (inst)->bank = bank;
        song.findInstrument (inst)->program = program;
        song.findInstrument (inst)->mixerChannel = 0;
        song.findInstrument (inst)->volume = 1.0f;
        const auto pat = song.addPattern ("P");
        song.addNote (pat, inst, { 0, 0.0, 1.0, key, 0.8f });
        const auto tr = song.addTrack ("T", model::TrackKind::midi);
        song.addPatternClip (tr, pat, 0.0);
        return peak (render (song, 0.0, 4.0));
    };
    int silent = 0;
    for (int p = 0; p < 128; ++p)
    {
        const auto level = play (0, p, 60);
        if (level < 1.0e-3)
        {
            ++silent;
            note ("MID-07", "silent program " + std::to_string (p) + " " + std::string (model::gm::programName (p)), level);
        }
    }
    note ("MID-07", "GM programs tested", 128);
    note ("MID-07", "GM programs silent", silent);
    CHECK (silent == 0);
    int silentKits = 0;
    for (const auto& kit : model::gm::kits())
        for (const int key : { 36, 38, 42 })
            if (kit.program != 56 && play (128, kit.program, key) < 1.0e-3)   // the SFX kit has effects, not drums, on these keys
            {
                ++silentKits;
                note ("MID-07", "silent kit key " + std::string (kit.name) + " " + std::to_string (key), 0);
            }
    note ("MID-07", "drum kits listed", static_cast<double> (model::gm::kits().size()));
    note ("MID-07", "silent kit/key pairs", silentKits);
    CHECK (silentKits == 0);
    CHECK (model::gm::kits().size() >= 12);   // the script lists 12 kits
    note ("MID-07", "key 36 label: " + std::string (model::gm::drumName (36)), 36);
    note ("MID-07", "key 38 label: " + std::string (model::gm::drumName (38)), 38);
    note ("MID-07", "key 42 label: " + std::string (model::gm::drumName (42)), 42);
    CHECK (model::gm::drumName (36).find ("Bass Drum") != std::string_view::npos);   // the GM name for a kick
    CHECK (model::gm::drumName (38).find ("Snare") != std::string_view::npos);
    CHECK (model::gm::drumName (42).find ("Closed Hi-Hat") != std::string_view::npos);
    // New instruments default to the Grand Piano.
    CHECK (model::gm::programName (0).find ("Piano") != std::string_view::npos);
   #endif
}

// =========================================================================================
// ENV / SYS · files, repeatability, failure paths
// =========================================================================================

TEST_CASE ("ENV-04 Save As keeps each version's edits", "[qa][env]")
{
    TempDir tmp;
    const auto t = writeWav (tmp / "T.wav", timingFixture());
    auto song = emptySong();
    for (int i = 0; i < 4; ++i)
        song.addTrack ("Audio " + std::to_string (i + 1), model::TrackKind::audio);
    song.tracks[0].name = "Lead";
    song.addAudioClip (song.tracks[0].id, t.getFullPathName().toStdString(), 4.0, 16.0);
    REQUIRE (app::saveProject (song, tmp / "A.mssong").ok());
    song.tracks[0].name = "Double";
    REQUIRE (app::saveProject (song, tmp / "B.mssong").ok());
    song.tracks[0].muted = true;
    REQUIRE (app::saveProject (song, tmp / "B.mssong").ok());
    model::Project a, b;
    REQUIRE (app::loadProject (tmp / "A.mssong", a).ok());
    REQUIRE (app::loadProject (tmp / "B.mssong", b).ok());
    CHECK (a.tracks[0].name == "Lead");
    CHECK_FALSE (a.tracks[0].muted);
    CHECK (a.tracks[0].clips[0].startBeat == 4.0);
    CHECK (b.tracks[0].name == "Double");
    CHECK (b.tracks[0].muted);
    CHECK (b.tracks[0].clips[0].startBeat == 4.0);
    CHECK (juce::File (a.tracks[0].clips[0].audioFile).existsAsFile());
}

TEST_CASE ("SYS-02 A missing source leaves the other track playing; restoring it restores playback", "[qa][sys]")
{
    TempDir tmp;
    auto song = emptySong();
    const auto one = writeWav (tmp / "one.wav", tone (2.0, 300, 300, 0.2f));
    const auto two = writeWav (tmp / "two.wav", tone (2.0, 700, 700, 0.2f));
    addAudio (song, "One", one, 0.0, 4.0);
    addAudio (song, "Two", two, 0.0, 4.0);
    REQUIRE (app::saveProject (song, tmp / "S.mssong").ok());
    const auto moved = tmp / "two-moved.wav";
    REQUIRE (two.moveFileTo (moved));
    model::Project back;
    REQUIRE (app::loadProject (tmp / "S.mssong", back).ok());
    const auto out = render (back, 0.0, 4.0);
    CHECK (magnitudeAt (out, 0, 300, 0.5, 1.5) > 0.01);
    CHECK (magnitudeAt (out, 0, 700, 0.5, 1.5) < 1.0e-4);   // nothing substituted
    REQUIRE (moved.moveFileTo (two));
    const auto restored = render (back, 0.0, 4.0);
    CHECK (magnitudeAt (restored, 0, 700, 0.5, 1.5) > 0.01);

    // Invalid media: an empty WAV and a text file do not read as audio.
    juce::AudioBuffer<float> buf;
    double sr = 0;
    (tmp / "empty.wav").replaceWithText ("");
    (tmp / "notes.wav").replaceWithText ("not audio");
    CHECK_FALSE (app::readAudioFile (tmp / "empty.wav", buf, sr).ok());
    CHECK_FALSE (app::readAudioFile (tmp / "notes.wav", buf, sr).ok());

    // A save to an unwritable place fails and the last good file stays readable.
    const auto denied = tmp / "denied";
    denied.createDirectory();
    denied.setReadOnly (true, false);
    const auto saved = app::saveProject (song, denied.getChildFile ("S.mssong"));
    note ("SYS-02", "save to read-only folder refused", saved.ok() ? 0 : 1);
    denied.setReadOnly (false, false);
    model::Project good;
    CHECK (app::loadProject (tmp / "S.mssong", good).ok());
}

TEST_CASE ("SYS-03 Two deterministic lossless renders match", "[qa][sys]")
{
    TempDir tmp;
    auto song = model::Project::createDemo();
    song.loopEnabled = false;
    auto o = plainExport (0.0, song.contentEndBeat());
    const auto a = app::exportSong (song, tmp / "a.wav", o);
    const auto b = app::exportSong (song, tmp / "b.wav", o);
    REQUIRE (a.result.ok());
    REQUIRE (b.result.ok());
    const auto ra = readBack (a.files[0]), rb = readBack (b.files[0]);
    REQUIRE (ra.audio.getNumSamples() == rb.audio.getNumSamples());
    float d = 0;
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < ra.audio.getNumSamples(); ++i)
            d = std::max (d, std::abs (ra.audio.getSample (c, i) - rb.audio.getSample (c, i)));
    note ("SYS-03", "demo render length s", ra.audio.getNumSamples() / rate);
    note ("SYS-03", "largest difference between two renders", d);
    CHECK (d == 0.0f);
}

// =========================================================================================
// VID · video through the user's FFmpeg
// =========================================================================================

TEST_CASE ("VID-01 VID-02 Frame-accurate seeks and container variants", "[qa][vid]")
{
    const auto fixtures = juce::File (juce::SystemStats::getEnvironmentVariable ("MS_QA_VIDEO", {}));
    const auto tools = app::video::findTools();
    if (! tools.found() || ! fixtures.isDirectory())
        SKIP ("FFmpeg or the video fixtures (MS_QA_VIDEO) are missing");
    // Fixture frames carry their frame number (25 fps) as 8 binary blocks, 20 px wide, low bit on the left.
    auto frameNumber = [&] (const juce::File& f, double seconds)
    {
        juce::String error;
        const auto img = app::video::frameAt (tools, f, seconds, 160, &error);
        INFO (error);
        REQUIRE (img.isValid());
        int n = 0;
        for (int bit = 0; bit < 8; ++bit)
            if (img.getPixelAt (bit * 20 + 10, img.getHeight() / 2).getBrightness() > 0.5f)
                n |= 1 << bit;
        return n;
    };
    for (const char* name : { "V.mp4", "V.mkv", "V.avi", "V.mov", "V.webm", "V.wmv" })
    {
        const auto f = fixtures.getChildFile (name);
        const auto info = app::video::probe (tools, f);
        note ("VID-02", std::string (name) + " probed duration s", info.duration);
        note ("VID-02", std::string (name) + " probed fps", info.fps);
        CHECK (info.error.isEmpty());
        CHECK (std::abs (info.duration - 10.0) < 0.1);
        CHECK (std::abs (info.fps - 25.0) < 0.01);
        for (const double t : { 2.0, 4.0, 6.0, 9.96 })
        {
            const auto frame = frameNumber (f, t);
            note ("VID-01", std::string (name) + " frame at " + std::to_string ((int) t) + " s (expected " + std::to_string ((int) (t * 25)) + ")", frame);
            CHECK (std::abs (frame - std::round (t * 25.0)) <= 1.0);   // within one frame (40 ms)
        }
    }
    const auto other = app::video::probe (tools, fixtures.getChildFile ("V2.mp4"));
    CHECK (other.width == 320);
    CHECK (std::abs (other.duration - 6.0) < 0.1);
    for (const char* bad : { "bad.mp4", "A-only.m4a" })
    {
        const auto info = app::video::probe (tools, fixtures.getChildFile (bad));
        note ("VID-02", std::string (bad) + " refused: " + info.error.toStdString(), info.error.isNotEmpty() ? 1 : 0);
        CHECK (info.error.isNotEmpty());
    }
}
