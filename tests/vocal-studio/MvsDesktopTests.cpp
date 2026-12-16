#include "MvsAnalysisWorker.h"
#include "MvsPluginProcessor.h"
#include "MvsPresetFormat.h"
#include "MvsProductInfo.h"
#include "MvsSessionFormat.h"
#include "MvsStandaloneEngine.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrSoother.h>
#include <ms/dsp/MrVocalStudio.h>
#include <ms/dsp/MrVocalStudioAnalysis.h>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <numbers>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using Catch::Approx;
namespace mvs = ms::mvs;
namespace vs  = ms::dsp::mrVocalStudio;
namespace soo = ms::dsp::mrSoother;

namespace
{
    constexpr double kPi = std::numbers::pi;

    struct ScopedTempDir
    {
        std::filesystem::path root;

        explicit ScopedTempDir (const char* tag)
        {
            static std::atomic<uint64_t> counter { 0 };
            const uint64_t id = ++counter;
            const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
            root = std::filesystem::temp_directory_path()
                 / ("mvs_test_" + std::string (tag) + "_" + std::to_string (now) + "_" + std::to_string (id));
            std::filesystem::create_directories (root);
        }

        ~ScopedTempDir()
        {
            std::error_code ec;
            std::filesystem::remove_all (root, ec);
        }
    };

    bool bufferAllFinite (const juce::AudioBuffer<float>& buf) noexcept
    {
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
        {
            const float* p = buf.getReadPointer (ch);
            for (int i = 0; i < buf.getNumSamples(); ++i)
                if (! std::isfinite (p[i]))
                    return false;
        }
        return true;
    }

    float bufferPeakAbs (const juce::AudioBuffer<float>& buf) noexcept
    {
        float peak = 0.0f;
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
        {
            const float* p = buf.getReadPointer (ch);
            for (int i = 0; i < buf.getNumSamples(); ++i)
                peak = std::max (peak, std::fabs (p[i]));
        }
        return peak;
    }

    void fillSine (std::vector<float>& dst, double freqHz, double sampleRate, float amp = 0.25f, double phase0 = 0.0)
    {
        for (size_t i = 0; i < dst.size(); ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            dst[i] = amp * static_cast<float> (std::sin (2.0 * kPi * freqHz * t + phase0));
        }
    }

    void fillVoicedSyntheticVocal (std::vector<float>& l, std::vector<float>& r, int numSamples, double sampleRate)
    {
        l.resize (static_cast<size_t> (numSamples));
        r.resize (static_cast<size_t> (numSamples));
        for (int i = 0; i < numSamples; ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            const double f0 = 220.0 * (1.0 + 0.015 * std::sin (2.0 * kPi * 5.0 * t));
            const double env = 0.5 * (1.0 - std::cos (2.0 * kPi * std::min (1.0, t / 0.05)));
            double s = 0.22 * std::sin (2.0 * kPi * f0 * t)
                     + 0.14 * std::sin (2.0 * kPi * 2.0 * f0 * t)
                     + 0.09 * std::sin (2.0 * kPi * 3.0 * f0 * t)
                     + 0.05 * std::sin (2.0 * kPi * 4.0 * f0 * t)
                     + 0.02 * std::sin (2.0 * kPi * 6800.0 * t);
            const float v = static_cast<float> (s * env);
            l[static_cast<size_t> (i)] = v;
            r[static_cast<size_t> (i)] = v;
        }
    }

    void fillAMinorTriad (std::vector<float>& l, std::vector<float>& r, int numSamples, double sampleRate)
    {
        l.resize (static_cast<size_t> (numSamples));
        r.resize (static_cast<size_t> (numSamples));
        // A3 (220 Hz), C4 (261.6256 Hz), E4 (329.6276 Hz), A4 (440 Hz)
        for (int i = 0; i < numSamples; ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            const double s = 0.18 * std::sin (2.0 * kPi * 220.0 * t)
                           + 0.16 * std::sin (2.0 * kPi * 261.6256 * t)
                           + 0.15 * std::sin (2.0 * kPi * 329.6276 * t)
                           + 0.10 * std::sin (2.0 * kPi * 440.0 * t);
            l[static_cast<size_t> (i)] = static_cast<float> (s);
            r[static_cast<size_t> (i)] = static_cast<float> (s);
        }
    }

    bool writeStereoWav (const std::filesystem::path& path,
                         const std::vector<float>& l,
                         const std::vector<float>& r,
                         double sampleRate,
                         int bitsPerSample = 24)
    {
        juce::WavAudioFormat wav;
        juce::File f (path.string());
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (f.createOutputStream());
        if (! stream)
            return false;
        auto writer = wav.createWriterFor (stream,
                                           juce::AudioFormatWriterOptions()
                                               .withSampleRate (sampleRate)
                                               .withNumChannels (2)
                                               .withBitsPerSample (bitsPerSample));
        if (! writer)
            return false;
        const int n = static_cast<int> (std::min (l.size(), r.size()));
        const float* ptrs[2] = { l.data(), r.data() };
        return writer->writeFromFloatArrays (ptrs, 2, n);
    }

    std::string readRawBytes (const std::filesystem::path& path)
    {
        std::ifstream ifs (path, std::ios::binary);
        return std::string ((std::istreambuf_iterator<char> (ifs)), std::istreambuf_iterator<char>());
    }
}

// =================================================================================================
// [mvs-manifest] Frozen Product Identity & 48-Parameter Manifest Parity
// =================================================================================================
TEST_CASE ("MvsProductInfo matches desktop manifest JSON", "[mvs-manifest]")
{
    const std::filesystem::path manifestPath (MVS_MANIFEST_PATH);
    REQUIRE (std::filesystem::exists (manifestPath));

    const std::string text = readRawBytes (manifestPath);
    REQUIRE (! text.empty());

    const juce::var parsed = juce::JSON::parse (juce::String (text));
    REQUIRE (parsed.isObject());
    auto* root = parsed.getDynamicObject();
    REQUIRE (root != nullptr);

    CHECK (root->getProperty ("productName").toString().toStdString() == mvs::productName);
    CHECK (root->getProperty ("publisher").toString().toStdString() == mvs::publisherName);
    CHECK (root->getProperty ("version").toString().toStdString() == mvs::productVersionString());
    CHECK (root->getProperty ("manufacturerCode").toString().toStdString() == mvs::manufacturerCode);
    CHECK (root->getProperty ("pluginCode").toString().toStdString() == mvs::pluginCode);
    CHECK (root->getProperty ("auMainType").toString().toStdString() == mvs::auMainType);

    auto* bundles = root->getProperty ("bundleIds").getDynamicObject();
    REQUIRE (bundles != nullptr);
    CHECK (bundles->getProperty ("app").toString().toStdString() == mvs::standaloneBundleId);
    CHECK (bundles->getProperty ("vst3").toString().toStdString() == mvs::vst3BundleId);
    CHECK (bundles->getProperty ("au").toString().toStdString() == mvs::auBundleId);

    const int jsonParamCount = static_cast<int> (root->getProperty ("parameterCount"));
    REQUIRE (jsonParamCount == 48);
    REQUIRE (mvs::totalPluginParamCount == 48);

    auto* paramsArr = root->getProperty ("parameters").getArray();
    REQUIRE (paramsArr != nullptr);
    REQUIRE (paramsArr->size() == mvs::totalPluginParamCount);

    const auto& manifest = mvs::frozenParamManifest();
    REQUIRE (static_cast<int> (manifest.size()) == mvs::totalPluginParamCount);

    for (int i = 0; i < mvs::totalPluginParamCount; ++i)
    {
        auto* item = (*paramsArr)[i].getDynamicObject();
        REQUIRE (item != nullptr);

        const auto& desc = manifest[static_cast<size_t> (i)];
        const int idx = static_cast<int> (item->getProperty ("index"));
        const std::string id   = item->getProperty ("id").toString().toStdString();
        const std::string name = item->getProperty ("name").toString().toStdString();
        const std::string unit = item->getProperty ("unit").toString().toStdString();
        const float minV = static_cast<float> (static_cast<double> (item->getProperty ("min")));
        const float maxV = static_cast<float> (static_cast<double> (item->getProperty ("max")));
        const float defV = static_cast<float> (static_cast<double> (item->getProperty ("default")));

        INFO ("Checking frozen parameter index " << i << " expected id=" << id << " actual id=" << desc.id);
        CHECK (idx == i);
        CHECK (desc.index == i);
        CHECK (desc.id == id);
        CHECK (desc.name == name);
        CHECK (desc.unit == unit);
        CHECK (desc.minValue == Approx (minV).margin (1.0e-5f));
        CHECK (desc.maxValue == Approx (maxV).margin (1.0e-5f));
        CHECK (desc.defaultValue == Approx (defV).margin (1.0e-5f));
        CHECK (mvs::findFrozenParamIndex (id) == i);
    }

    CHECK (mvs::findFrozenParamIndex ("nonexistent_param_id") == -1);

    // Catalog summary parity (111 factory presets, 44 Mr. Soother child presets, 12 Moments, 16 slots)
    auto* catalog = root->getProperty ("catalogSummary").getDynamicObject();
    REQUIRE (catalog != nullptr);
    auto* parentPresets = catalog->getProperty ("parentPresets").getDynamicObject();
    REQUIRE (parentPresets != nullptr);
    CHECK (static_cast<int> (parentPresets->getProperty ("total")) == 111);
    CHECK (static_cast<int> (ms::dsp::builtInPresets (ms::dsp::EffectType::mrVocalStudio).size()) == 111);
    CHECK (static_cast<int> (catalog->getProperty ("mrSootherChildPresets")) == 44);
    CHECK (static_cast<int> (ms::dsp::builtInPresets (ms::dsp::EffectType::mrSoother).size()) == 44);

    auto* moments = catalog->getProperty ("vocalMomentActions").getDynamicObject();
    REQUIRE (moments != nullptr);
    CHECK (static_cast<int> (moments->getProperty ("count")) == 12);
    CHECK (vs::momentCount == 12);
    CHECK (static_cast<int> (vs::allMoments().size()) == 12);

    auto* rack = catalog->getProperty ("rack").getDynamicObject();
    REQUIRE (rack != nullptr);
    CHECK (static_cast<int> (rack->getProperty ("maxSlots")) == vs::maxSlots);
    CHECK (static_cast<int> (rack->getProperty ("defaultPopulatedSlots")) == vs::defaultPopulatedSlots);
}

// =================================================================================================
// [mvs-preset] Portable .mvpreset Round-Trip, Sanitization & Hostile Input Rejection
// =================================================================================================
TEST_CASE ("Portable .mvpreset round-trip, atomic file I/O, and sanitization", "[mvs-preset]")
{
    ScopedTempDir tmp ("preset");

    mvs::PresetFileData src {};
    src.schemaVersion = mvs::presetSchemaVersion;
    src.id            = "user_pop_lead_01";
    src.name          = "Modern Pop Lead Custom";
    src.role          = "Lead Vocal";
    src.collection    = "Modern Pop";
    src.author        = "Studio Engineer";
    src.description   = "Crisp pop lead chain with controlled air.";
    src.tags          = { "pop", "bright", "lead" };
    src.favorite      = true;

    const auto& dspSpecs = vs::specs();
    for (int i = 0; i < mvs::outerParamCount; ++i)
        src.outerParams[static_cast<size_t> (i)] = dspSpecs[static_cast<size_t> (i)].defaultValue;
    src.outerParams[vs::inputTrimDbIndex]    = -2.5f;
    src.outerParams[vs::outputTrimDbIndex]   = 1.25f;
    src.outerParams[vs::macroWarmthIndex]    = 35.0f;
    src.outerParams[vs::macroPresenceIndex]  = 52.0f;
    src.outerParams[vs::macroAirIndex]       = 40.0f;
    src.outerParams[vs::macroMixIndex]       = 88.0f;

    src.rackState = vs::defaultRackState();
    REQUIRE (! src.rackState.children.empty());
    src.rackState.children[0].bypassed = false;
    src.rackState.children[0].locked = true;

    src.assignableMap[0] = { src.rackState.children[0].childId, "drive", 0.0f, 100.0f };
    src.assignableMap[3] = { src.rackState.children[1].childId, "mix", 10.0f, 90.0f };

    const std::string encoded = mvs::encodePresetJson (src);
    REQUIRE (! encoded.empty());
    REQUIRE (encoded.size() < mvs::maxPresetFileBytes);
    CHECK (mvs::isSafePortableString (encoded));

    // Must never contain device settings, secrets, monitor modes, or personal paths
    CHECK (encoded.find ("audioDevice") == std::string::npos);
    CHECK (encoded.find ("apiKey") == std::string::npos);
    CHECK (encoded.find ("soloChild") == std::string::npos);
    CHECK (encoded.find ("C:\\") == std::string::npos);
    CHECK (encoded.find ("/Users/") == std::string::npos);

    // Atomic file save & load
    const auto presetPath = tmp.root / "pop_lead.mvpreset";
    std::string err;
    REQUIRE (mvs::savePresetFile (presetPath, src, &err));
    CHECK (std::filesystem::exists (presetPath));
    CHECK (! std::filesystem::exists (std::filesystem::path (presetPath.string() + ".tmp")));

    mvs::PresetFileData dst {};
    REQUIRE (mvs::loadPresetFile (presetPath, dst, &err));
    CHECK (dst.schemaVersion == src.schemaVersion);
    CHECK (dst.id == src.id);
    CHECK (dst.name == src.name);
    CHECK (dst.role == src.role);
    CHECK (dst.collection == src.collection);
    CHECK (dst.author == src.author);
    CHECK (dst.description == src.description);
    CHECK (dst.favorite == src.favorite);
    CHECK (dst.tags == src.tags);

    for (int i = 0; i < mvs::outerParamCount; ++i)
        CHECK (dst.outerParams[static_cast<size_t> (i)] == Approx (src.outerParams[static_cast<size_t> (i)]).margin (1.0e-4f));

    CHECK (dst.rackState.children.size() == src.rackState.children.size());
    CHECK (dst.rackState.children[0].bypassed == false);
    CHECK (dst.rackState.children[0].locked == true);
    CHECK (dst.assignableMap[0] == src.assignableMap[0]);
    CHECK (dst.assignableMap[3] == src.assignableMap[3]);

    // Personal paths & URLs in metadata are sanitized out on encode
    mvs::PresetFileData leaky = src;
    leaky.author      = "C:\\Users\\alice\\secrets.txt";
    leaky.description = "See https://example.com/private and /Users/alice/Desktop";
    const std::string sanitizedJson = mvs::encodePresetJson (leaky);
    CHECK (sanitizedJson.find ("alice") == std::string::npos);
    CHECK (sanitizedJson.find ("https://") == std::string::npos);
    CHECK (sanitizedJson.find ("C:\\") == std::string::npos);
    CHECK (mvs::isSafePortableString (sanitizedJson));
}

TEST_CASE ("Hostile .mvpreset inputs are rejected atomically", "[mvs-preset]")
{
    mvs::PresetFileData sentinel {};
    sentinel.id = "sentinel_keep_me";
    sentinel.name = "Untouched Sentinel";
    sentinel.outerParams[vs::macroWarmthIndex] = 42.0f;

    auto expectReject = [&] (std::string_view payload, const char* label)
    {
        INFO ("Hostile payload: " << label);
        mvs::PresetFileData target = sentinel;
        std::string err;
        CHECK_FALSE (mvs::decodePresetJson (payload, target, &err));
        CHECK (! err.empty());
        CHECK (target.id == sentinel.id);
        CHECK (target.name == sentinel.name);
        CHECK (target.outerParams[vs::macroWarmthIndex] == Approx (42.0f));
    };

    expectReject ("", "empty");
    expectReject ("{not valid json", "malformed");
    expectReject ("{\"format\":\"other\",\"schemaVersion\":1}", "wrong format");

    // Valid baseline to mutate
    mvs::PresetFileData base {};
    base.id = "base";
    base.name = "Base";
    const std::string validJson = mvs::encodePresetJson (base);

    // Path traversal
    {
        std::string trav = validJson;
        const auto pos = trav.find ("\"Base\"");
        REQUIRE (pos != std::string::npos);
        trav.replace (pos, 6, "\"../../etc/passwd\"");
        expectReject (trav, "path traversal");
    }

    // Oversized (> 256 KB)
    {
        std::string huge (300000, ' ');
        huge.replace (0, validJson.size(), validJson);
        expectReject (huge, "oversized >256KB");
    }

    // Future schemaVersion
    {
        std::string future = validJson;
        const auto pos = future.find ("\"schemaVersion\": 1");
        REQUIRE (pos != std::string::npos);
        future.replace (pos, 18, "\"schemaVersion\": 99");
        expectReject (future, "future schemaVersion");
    }

    // SchemaVersion 0
    {
        std::string zeroVer = validJson;
        const auto pos = zeroVer.find ("\"schemaVersion\": 1");
        REQUIRE (pos != std::string::npos);
        zeroVer.replace (pos, 18, "\"schemaVersion\": 0");
        expectReject (zeroVer, "schemaVersion 0");
    }

    // Non-ASCII byte injection
    {
        std::string nonAscii = validJson;
        const auto pos = nonAscii.find ("\"Base\"");
        REQUIRE (pos != std::string::npos);
        nonAscii.replace (pos, 6, "\"B\xC3\xA9se\"");
        expectReject (nonAscii, "non-ASCII UTF-8");
    }

    // Corrupted rackState blob
    {
        std::string badRack = validJson;
        const auto pos = badRack.find ("\"rackState\": \"");
        REQUIRE (pos != std::string::npos);
        const auto endQ = badRack.find ("\",", pos + 14);
        REQUIRE (endQ != std::string::npos);
        badRack.replace (pos + 14, endQ - (pos + 14), "CORRUPT_RACK_STATE_BLOB");
        expectReject (badRack, "corrupted rackState");
    }
}

// =================================================================================================
// [mvs-session] Standalone .mvsession Atomic Save/Load, Relink, Schema Guard, Collect Media
// =================================================================================================
TEST_CASE ("Standalone .mvsession round-trip, relink detection, newer schema read-only, and Collect Media", "[mvs-session]")
{
    ScopedTempDir tmp ("session");
    const auto sessionDir = tmp.root / "MySong";
    const auto extDir     = tmp.root / "ExternalAudio";
    std::filesystem::create_directories (sessionDir);
    std::filesystem::create_directories (extDir);

    // Create two real external WAV files + one intentionally missing file
    std::vector<float> sigL (4800, 0.0f), sigR (4800, 0.0f);
    fillSine (sigL, 330.0, 48000.0, 0.2f);
    fillSine (sigR, 330.0, 48000.0, 0.2f);
    const auto extTakePath = extDir / "lead_take_01.wav";
    const auto extBackPath = extDir / "backing_beat.wav";
    REQUIRE (writeStereoWav (extTakePath, sigL, sigR, 48000.0, 24));
    REQUIRE (writeStereoWav (extBackPath, sigL, sigR, 48000.0, 24));

    mvs::SessionDocument doc = mvs::makeDefaultSession();
    doc.sessionName = "Midnight Demo";
    doc.bpm = 128.5;
    doc.keyTonic = 9; // A
    doc.keyScale = 2; // Minor
    doc.selectionStartSec = 1.5;
    doc.selectionEndSec = 8.25;
    doc.loopEnabled = true;
    doc.recordingOffsetSamples = -64;
    doc.activeTakeIndex = 0;

    mvs::SessionTake take1 {};
    take1.id = "take_1";
    take1.name = "Lead Verse 1";
    take1.dryPath = extTakePath.generic_string();
    take1.processedPath = "media/missing_processed.wav";
    take1.trimStartSec = 0.25;
    take1.trimEndSec = 12.0;
    take1.fadeInSec = 0.01;
    take1.fadeOutSec = 0.02;
    take1.gainDb = 1.5f;
    take1.muted = false;
    doc.takes.push_back (take1);

    doc.backingTrack.path = extBackPath.generic_string();
    doc.backingTrack.gainDb = -4.5f;
    doc.backingTrack.muted = false;
    doc.backingTrack.keySource = true;

    doc.lyrics.push_back ({ 0.5, 3.2, "City lights fading into gold" });
    doc.lyrics.push_back ({ 3.4, 6.8, "Echoes in the midnight cold" });

    mvs::TimedMomentItem m1 {};
    m1.kind = static_cast<int> (vs::MomentKind::lastWordEcho);
    m1.startSec = 2.8;
    m1.endSec = 3.2;
    m1.wetMix = 0.72f;
    m1.fadeMs = 20.0f;
    m1.tailSec = 1.5f;
    m1.stutterDivision = 1;
    doc.moments.push_back (m1);

    doc.outerParams[vs::macroSpaceIndex] = 45.0f;
    doc.assignableMap[0] = { doc.rackState.children[0].childId, "drive", 0.0f, 100.0f };
    doc.recovery.dirty = true;
    doc.recovery.autosaveTimestampUtc = "20261216_180000";
    doc.recovery.partialTakePath = "media/partial_01.wav";

    const auto sessionPath = sessionDir / "midnight.mvsession";
    std::string err;
    REQUIRE (mvs::saveSessionFile (sessionPath, doc, &err));
    CHECK (std::filesystem::exists (sessionPath));
    CHECK (! std::filesystem::exists (std::filesystem::path (sessionPath.string() + ".tmp")));

    mvs::SessionDocument loaded {};
    REQUIRE (mvs::loadSessionFile (sessionPath, loaded, &err));
    CHECK_FALSE (loaded.readOnlyNewerSchema);
    CHECK (loaded.sessionName == doc.sessionName);
    CHECK (loaded.bpm == Approx (doc.bpm));
    CHECK (loaded.keyTonic == doc.keyTonic);
    CHECK (loaded.keyScale == doc.keyScale);
    CHECK (loaded.selectionStartSec == Approx (doc.selectionStartSec));
    CHECK (loaded.selectionEndSec == Approx (doc.selectionEndSec));
    CHECK (loaded.loopEnabled == doc.loopEnabled);
    CHECK (loaded.recordingOffsetSamples == doc.recordingOffsetSamples);
    CHECK (loaded.activeTakeIndex == 0);
    REQUIRE (loaded.takes.size() == 1);
    CHECK (loaded.takes[0].id == take1.id);
    CHECK (loaded.takes[0].dryPath == take1.dryPath);
    CHECK (loaded.takes[0].gainDb == Approx (take1.gainDb));
    CHECK (loaded.backingTrack.path == doc.backingTrack.path);
    CHECK (loaded.backingTrack.gainDb == Approx (doc.backingTrack.gainDb));
    REQUIRE (loaded.lyrics.size() == 2);
    CHECK (loaded.lyrics[0].text == "City lights fading into gold");
    REQUIRE (loaded.moments.size() == 1);
    CHECK (loaded.moments[0].kind == m1.kind);
    CHECK (loaded.moments[0].wetMix == Approx (m1.wetMix));
    CHECK (loaded.outerParams[vs::macroSpaceIndex] == Approx (45.0f));
    CHECK (loaded.assignableMap[0] == doc.assignableMap[0]);
    CHECK (loaded.recovery.dirty == true);
    CHECK (loaded.recovery.partialTakePath == "media/partial_01.wav");

    // Missing media relink detection
    const auto missing = mvs::findMissingSessionMedia (loaded, sessionDir);
    REQUIRE (missing.size() == 1);
    CHECK (missing[0].ownerRole == "take:processed");
    CHECK (missing[0].takeIndex == 0);
    CHECK (missing[0].storedPath == "media/missing_processed.wav");

    // Collect Media copies existing external files into <sessionDir>/media/ and rewrites paths
    loaded.takes[0].processedPath.clear();
    REQUIRE (mvs::collectSessionMedia (loaded, sessionDir, &err));
    CHECK (loaded.takes[0].dryPath == "media/lead_take_01.wav");
    CHECK (loaded.backingTrack.path == "media/backing_beat.wav");
    CHECK (std::filesystem::exists (sessionDir / "media" / "lead_take_01.wav"));
    CHECK (std::filesystem::exists (sessionDir / "media" / "backing_beat.wav"));
    CHECK (mvs::findMissingSessionMedia (loaded, sessionDir).empty());

    // Newer schemaVersion sets readOnlyNewerSchema=true without losing readable fields,
    // and saveSessionFile refuses to overwrite a read-only newer-schema session.
    std::string futureJson = mvs::encodeSessionJson (loaded);
    const auto verPos = futureJson.find ("\"schemaVersion\": 1");
    REQUIRE (verPos != std::string::npos);
    futureJson.replace (verPos, 18, "\"schemaVersion\": 5");

    mvs::SessionDocument futureDoc {};
    REQUIRE (mvs::decodeSessionJson (futureJson, futureDoc, &err));
    CHECK (futureDoc.schemaVersion == 5);
    CHECK (futureDoc.readOnlyNewerSchema == true);
    CHECK (futureDoc.sessionName == "Midnight Demo");
    CHECK (futureDoc.takes.size() == 1);
    CHECK (futureDoc.lyrics.size() == 2);
    CHECK_FALSE (mvs::saveSessionFile (sessionPath, futureDoc, &err));
    CHECK (! err.empty());
}

// =================================================================================================
// [mvs-worker] PreRackCaptureRing SPSC & MvsAnalysisWorker Async + Cancellation
// =================================================================================================
TEST_CASE ("PreRackCaptureRing SPSC integrity, wrap-around, and NaN guard", "[mvs-worker]")
{
    mvs::PreRackCaptureRing ring (4096);
    CHECK (ring.availableSamples() == 0);

    // Push 6000 samples (> 4096 capacity) with deterministic ramp values
    std::vector<float> inL (6000), inR (6000);
    for (int i = 0; i < 6000; ++i)
    {
        inL[static_cast<size_t> (i)] = static_cast<float> (i) * 0.0001f;
        inR[static_cast<size_t> (i)] = -static_cast<float> (i) * 0.0001f;
    }
    ring.push (inL.data(), inR.data(), 2500, 48000.0);
    CHECK (ring.availableSamples() == 2500);

    ring.push (inL.data() + 2500, inR.data() + 2500, 3500, 48000.0);
    CHECK (ring.availableSamples() == 4096);

    std::vector<float> outL, outR;
    const double sr = ring.snapshot (outL, outR, 4096);
    CHECK (sr == Approx (48000.0));
    REQUIRE (outL.size() == 4096);
    REQUIRE (outR.size() == 4096);

    // Should contain samples [6000 - 4096, 6000) == [1904, 6000)
    CHECK (outL.front() == Approx (1904.0f * 0.0001f).margin (1.0e-6f));
    CHECK (outR.front() == Approx (-1904.0f * 0.0001f).margin (1.0e-6f));
    CHECK (outL.back()  == Approx (5999.0f * 0.0001f).margin (1.0e-6f));
    CHECK (outR.back()  == Approx (-5999.0f * 0.0001f).margin (1.0e-6f));

    // NaN/Inf sanitized to 0.0f
    ring.reset();
    CHECK (ring.availableSamples() == 0);
    const float badL[4] = { 0.5f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -0.5f };
    ring.push (badL, nullptr, 4, 44100.0);
    const double sr2 = ring.snapshot (outL, outR, 16);
    CHECK (sr2 == Approx (44100.0));
    REQUIRE (outL.size() == 4);
    CHECK (outL[0] == Approx (0.5f));
    CHECK (outL[1] == 0.0f);
    CHECK (outL[2] == 0.0f);
    CHECK (outL[3] == Approx (-0.5f));
    CHECK (outR[0] == Approx (0.5f));
}

TEST_CASE ("MvsAnalysisWorker async Analyze, Key Finder, and cancellation safety", "[mvs-worker]")
{
    mvs::MvsAnalysisWorker worker;

    // 1. Async Smart Vocal Analyze
    {
        std::vector<float> l, r;
        fillVoicedSyntheticVocal (l, r, 48000 * 2, 48000.0);

        std::mutex mtx;
        std::condition_variable cv;
        bool done = false;
        uint64_t cbEpoch = 0;
        vs::VocalTakeAnalysis analysis {};

        const uint64_t reqEpoch = worker.requestAnalyze (
            std::move (l), std::move (r), 48000.0, {},
            [&] (uint64_t ep, vs::VocalTakeAnalysis res)
            {
                std::lock_guard<std::mutex> lock (mtx);
                cbEpoch = ep;
                analysis = std::move (res);
                done = true;
                cv.notify_all();
            });

        std::unique_lock<std::mutex> lock (mtx);
        REQUIRE (cv.wait_for (lock, std::chrono::seconds (10), [&] { return done; }));
        CHECK (cbEpoch == reqEpoch);
        CHECK (analysis.valid);
        CHECK (std::isfinite (analysis.activeRmsDb));
        CHECK (std::isfinite (analysis.proposedInputTrimDb));
    }

    // 2. Async Smart Key Finder
    {
        std::vector<float> l, r;
        fillAMinorTriad (l, r, 48000 * 2, 48000.0);

        std::mutex mtx;
        std::condition_variable cv;
        bool done = false;
        uint64_t cbEpoch = 0;
        vs::AudioKeyAnalysis keyRes {};

        const uint64_t reqEpoch = worker.requestKeyFinder (
            std::move (l), std::move (r), 48000.0,
            [&] (uint64_t ep, vs::AudioKeyAnalysis res)
            {
                std::lock_guard<std::mutex> lock (mtx);
                cbEpoch = ep;
                keyRes = std::move (res);
                done = true;
                cv.notify_all();
            });

        std::unique_lock<std::mutex> lock (mtx);
        REQUIRE (cv.wait_for (lock, std::chrono::seconds (10), [&] { return done; }));
        CHECK (cbEpoch == reqEpoch);
        CHECK (keyRes.valid);
        CHECK (! keyRes.candidates.empty());
    }

    // 3. Cancellation advances epoch and suppresses stale callbacks cleanly
    {
        std::atomic<int> staleCalls { 0 };
        std::vector<float> l, r;
        fillVoicedSyntheticVocal (l, r, 48000 * 3, 48000.0);

        const uint64_t ep1 = worker.requestAnalyze (
            l, r, 48000.0, {},
            [&] (uint64_t, vs::VocalTakeAnalysis)
            {
                staleCalls.fetch_add (1, std::memory_order_relaxed);
            });
        worker.cancelCurrent();
        CHECK (worker.currentEpoch() > ep1);

        // Wait briefly for worker to return to idle
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (5);
        while (worker.isBusy() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        CHECK_FALSE (worker.isBusy());
    }
}

// =================================================================================================
// [mvs-plugin] Headless MvsPluginProcessor Lifecycle, Bus Layouts, DSP, Automation, Presets, State
// =================================================================================================
TEST_CASE ("MvsPluginProcessor frozen parameters, bus layouts, and sidechain isolation", "[mvs-plugin]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    mvs::MvsPluginProcessor proc;

    // 48 frozen parameters & getBypassParameter()
    const auto& params = proc.getParameters();
    REQUIRE (params.size() == mvs::totalPluginParamCount);
    REQUIRE (proc.getBypassParameter() != nullptr);
    CHECK (proc.getBypassParameter() == params[mvs::globalBypassParamIndex]);

    const auto& manifest = mvs::frozenParamManifest();
    for (int i = 0; i < mvs::totalPluginParamCount; ++i)
    {
        auto* pWithId = dynamic_cast<juce::AudioProcessorParameterWithID*> (params[i]);
        REQUIRE (pWithId != nullptr);
        CHECK (pWithId->getParameterID().toStdString() == manifest[static_cast<size_t> (i)].id);
    }

    // Supported & rejected bus layouts
    auto makeLayout = [] (juce::AudioChannelSet inMain, juce::AudioChannelSet outMain, juce::AudioChannelSet sc)
    {
        juce::AudioProcessor::BusesLayout l;
        l.inputBuses.add (inMain);
        l.inputBuses.add (sc);
        l.outputBuses.add (outMain);
        return l;
    };

    CHECK (proc.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),   juce::AudioChannelSet::mono(),   juce::AudioChannelSet::disabled())));
    CHECK (proc.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo(), juce::AudioChannelSet::disabled())));
    CHECK (proc.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),   juce::AudioChannelSet::stereo(), juce::AudioChannelSet::disabled())));
    CHECK (proc.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo(), juce::AudioChannelSet::mono())));
    CHECK (proc.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())));
    CHECK_FALSE (proc.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::mono(), juce::AudioChannelSet::disabled())));
    CHECK_FALSE (proc.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::create5point1(), juce::AudioChannelSet::create5point1(), juce::AudioChannelSet::disabled())));

    // Sidechain active must NEVER leak into main output when main input is silent
    REQUIRE (proc.setBusesLayout (makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())));
    proc.prepareToPlay (48000.0, 512);
    {
        juce::AudioBuffer<float> buf (4, 512); // ch 0,1 main; ch 2,3 sidechain
        buf.clear();
        for (int i = 0; i < 512; ++i)
        {
            const float sc = 0.8f * static_cast<float> (std::sin (2.0 * kPi * 1000.0 * static_cast<double> (i) / 48000.0));
            buf.setSample (2, i, sc);
            buf.setSample (3, i, sc);
        }
        juce::MidiBuffer midi;
        proc.processBlock (buf, midi);
        REQUIRE (bufferAllFinite (buf));

        float mainPeak = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 512; ++i)
                mainPeak = std::max (mainPeak, std::fabs (buf.getSample (ch, i)));
        CHECK (mainPeak < 1.0e-6f);
    }

    // Mono->Mono and Mono->Stereo processing produce finite output
    for (auto outSet : { juce::AudioChannelSet::mono(), juce::AudioChannelSet::stereo() })
    {
        REQUIRE (proc.setBusesLayout (makeLayout (juce::AudioChannelSet::mono(), outSet, juce::AudioChannelSet::disabled())));
        proc.prepareToPlay (48000.0, 256);
        const int numCh = std::max (proc.getTotalNumInputChannels(), proc.getTotalNumOutputChannels());
        juce::AudioBuffer<float> buf (numCh, 256);
        buf.clear();
        for (int i = 0; i < 256; ++i)
            buf.setSample (0, i, 0.25f * static_cast<float> (std::sin (2.0 * kPi * 440.0 * static_cast<double> (i) / 48000.0)));
        juce::MidiBuffer midi;
        proc.processBlock (buf, midi);
        CHECK (bufferAllFinite (buf));
    }
    proc.releaseResources();
}

TEST_CASE ("MvsPluginProcessor sample rates, odd/zero/oversized block sizes, and MIDI input", "[mvs-plugin]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    mvs::MvsPluginProcessor proc;

    const std::array<double, 5> sampleRates = { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 };
    const std::array<int, 8> blockSizes = { 0, 1, 17, 32, 128, 512, 2048, 5000 };

    proc.setOuterParam (vs::macroWarmthIndex, 35.0f);
    proc.setOuterParam (vs::macroCompIndex, 40.0f);
    proc.setOuterParam (vs::macroSpaceIndex, 25.0f);

    for (double sr : sampleRates)
    {
        proc.prepareToPlay (sr, 512);
        for (int bs : blockSizes)
        {
            juce::AudioBuffer<float> buf (2, bs);
            for (int i = 0; i < bs; ++i)
            {
                const float s = 0.2f * static_cast<float> (std::sin (2.0 * kPi * 261.6256 * static_cast<double> (i) / sr));
                buf.setSample (0, i, s);
                buf.setSample (1, i, s);
            }
            juce::MidiBuffer midi;
            if (bs > 0)
            {
                midi.addEvent (juce::MidiMessage::noteOn (1, 64, static_cast<juce::uint8> (100)), 0);
                if (bs > 4)
                    midi.addEvent (juce::MidiMessage::noteOff (1, 64), bs - 1);
            }
            proc.processBlock (buf, midi);
            CHECK (bufferAllFinite (buf));
        }
    }
    proc.releaseResources();
}

TEST_CASE ("MvsPluginProcessor delay-aligned bypass null (< -100 dBFS) and Tracking/Mixing latency", "[mvs-plugin]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    mvs::MvsPluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);

    // Engage active stages + macros so non-bypassed path genuinely alters the signal
    proc.setOuterParam (vs::macroWarmthIndex, 60.0f);
    proc.setOuterParam (vs::macroPresenceIndex, 55.0f);
    proc.setOuterParam (vs::macroCompIndex, 50.0f);
    proc.setOuterParam (vs::macroSpaceIndex, 40.0f);

    // Enable bypass and settle crossfade
    proc.setBypassed (true);
    {
        juce::AudioBuffer<float> settle (2, 512);
        juce::MidiBuffer midi;
        for (int b = 0; b < 6; ++b)
        {
            settle.clear();
            proc.processBlock (settle, midi);
        }
    }

    const int latency = proc.getLatencySamples();
    const int totalSamples = 4096 + latency;
    std::vector<float> dryL (static_cast<size_t> (totalSamples), 0.0f);
    std::vector<float> dryR (static_cast<size_t> (totalSamples), 0.0f);
    dryL[256] = 0.8f;
    dryR[256] = -0.8f;
    for (int i = 512; i < totalSamples; ++i)
    {
        const float s = 0.35f * static_cast<float> (std::sin (2.0 * kPi * 440.0 * static_cast<double> (i) / 48000.0));
        dryL[static_cast<size_t> (i)] += s;
        dryR[static_cast<size_t> (i)] += s * 0.7f;
    }

    std::vector<float> wetL = dryL;
    std::vector<float> wetR = dryR;
    juce::MidiBuffer midi;
    for (int pos = 0; pos < totalSamples; pos += 512)
    {
        const int n = std::min (512, totalSamples - pos);
        juce::AudioBuffer<float> block (2, n);
        std::copy_n (wetL.data() + pos, n, block.getWritePointer (0));
        std::copy_n (wetR.data() + pos, n, block.getWritePointer (1));
        proc.processBlock (block, midi);
        std::copy_n (block.getReadPointer (0), n, wetL.data() + pos);
        std::copy_n (block.getReadPointer (1), n, wetR.data() + pos);
    }

    float worstResidual = 0.0f;
    for (int i = 0; i + latency < totalSamples; ++i)
    {
        worstResidual = std::max (worstResidual, std::fabs (wetL[static_cast<size_t> (i + latency)] - dryL[static_cast<size_t> (i)]));
        worstResidual = std::max (worstResidual, std::fabs (wetR[static_cast<size_t> (i + latency)] - dryR[static_cast<size_t> (i)]));
    }
    CHECK (worstResidual < 1.0e-5f); // < -100 dBFS

    // Tracking vs Mixing latency switch
    proc.setBypassed (false);
    auto rack = proc.readRackState();
    for (auto& ch : rack.children)
        if (ch.effectType == "mrSoother" || ch.effectType == "mrDenoise" || ch.effectType == "mrAutoPitch")
            ch.bypassed = false;
    REQUIRE (proc.applyRackState (rack));

    auto runOneBlock = [&] ()
    {
        juce::AudioBuffer<float> block (2, 512);
        for (int i = 0; i < 512; ++i)
        {
            const float s = 0.2f * static_cast<float> (std::sin (2.0 * kPi * 300.0 * static_cast<double> (i) / 48000.0));
            block.setSample (0, i, s);
            block.setSample (1, i, s);
        }
        proc.processBlock (block, midi);
        CHECK (bufferAllFinite (block));
    };

    proc.setOuterParam (vs::trackingModeIndex, 0.0f); // Mixing
    runOneBlock();
    const int mixingLat = proc.getLatencySamples();

    proc.setOuterParam (vs::trackingModeIndex, 1.0f); // Tracking
    runOneBlock();
    const int trackingLat = proc.getLatencySamples();
    CHECK (trackingLat <= mixingLat);
    CHECK (trackingLat <= 192);

    proc.setOuterParam (vs::trackingModeIndex, 0.0f); // Back to Mixing
    runOneBlock();
    const int restoredMixingLat = proc.getLatencySamples();
    CHECK (restoredMixingLat == mixingLat);
}

TEST_CASE ("MvsPluginProcessor assignable automation slots survive rack reorder", "[mvs-plugin]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    mvs::MvsPluginProcessor proc;
    proc.prepareToPlay (48000.0, 256);

    auto rack = proc.readRackState();
    REQUIRE (rack.children.size() >= 4);

    // Find a child stage with a known continuous numeric parameter from its ParamSpec
    std::string targetChildId;
    std::string targetParamId;
    float targetMin = 0.0f;
    float targetMax = 1.0f;
    for (const auto& ch : rack.children)
    {
        const auto etOpt = ms::dsp::effectTypeFromString (ch.effectType);
        if (! etOpt.has_value())
            continue;
        for (const auto& sp : ms::dsp::paramSpecs (*etOpt))
        {
            if (! sp.toggle && (sp.choices == nullptr || sp.choices[0] == '\0') && sp.max > sp.min + 1.0f)
            {
                targetChildId = ch.childId;
                targetParamId = sp.id;
                targetMin = sp.min;
                targetMax = sp.max;
                break;
            }
        }
        if (! targetChildId.empty())
            break;
    }
    REQUIRE (! targetChildId.empty());
    REQUIRE (! targetParamId.empty());

    // Bind host slot 0 (mvs_assign_01) to (targetChildId, targetParamId)
    const mvs::AssignableBinding binding { targetChildId, targetParamId, targetMin, targetMax };
    REQUIRE (proc.setAssignableBinding (0, binding));
    CHECK (proc.getAssignableMap()[0] == binding);

    // Move that child stage to a different index in the rack
    REQUIRE (proc.moveChild (targetChildId, static_cast<int> (rack.children.size()) - 1));

    // Drive host parameter mvs_assign_01 to 0.75
    auto* assignParam = proc.getParameters()[mvs::assignSlotBaseIndex];
    REQUIRE (assignParam != nullptr);
    assignParam->setValueNotifyingHost (0.75f);

    juce::AudioBuffer<float> buf (2, 256);
    buf.clear();
    juce::MidiBuffer midi;
    proc.processBlock (buf, midi);

    const float expectedVal = targetMin + 0.75f * (targetMax - targetMin);
    const auto readBack = proc.getChildParam (targetChildId, targetParamId);
    REQUIRE (readBack.has_value());
    CHECK (*readBack == Approx (expectedVal).margin (0.25f));
}

TEST_CASE ("MvsPluginProcessor loads all 111 factory presets, 44 Mr. Soother presets, and 12 Moments cleanly", "[mvs-plugin]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    mvs::MvsPluginProcessor proc;
    proc.prepareToPlay (48000.0, 256);

    juce::AudioBuffer<float> buf (2, 256);
    juce::MidiBuffer midi;

    auto processTestBlock = [&] ()
    {
        for (int i = 0; i < 256; ++i)
        {
            const float s = 0.2f * static_cast<float> (std::sin (2.0 * kPi * 330.0 * static_cast<double> (i) / 48000.0));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        proc.processBlock (buf, midi);
        REQUIRE (bufferAllFinite (buf));
        CHECK (bufferPeakAbs (buf) < 64.0f);
    };

    // 1. All 111 Mr. Vocal Studio factory presets (Init + V01..V98 + I01..I12)
    const auto& vsPresets = ms::dsp::builtInPresets (ms::dsp::EffectType::mrVocalStudio);
    REQUIRE (vsPresets.size() == 111);
    for (const auto& p : vsPresets)
    {
        INFO ("Factory preset: " << p.id);
        REQUIRE (proc.loadFactoryPreset (p.id));
        processTestBlock();
    }

    // 2. All 44 Mr. Soother child presets on the embedded 03b mrSoother stage
    proc.loadInitPreset();
    auto rack = proc.readRackState();
    std::string sootherId;
    for (const auto& ch : rack.children)
    {
        if (ch.effectType == "mrSoother")
        {
            sootherId = ch.childId;
            break;
        }
    }
    REQUIRE (! sootherId.empty());
    REQUIRE (proc.setChildBypass (sootherId, false));

    const auto& sootherPresets = ms::dsp::builtInPresets (ms::dsp::EffectType::mrSoother);
    REQUIRE (sootherPresets.size() == 44);
    for (const auto& sp : sootherPresets)
    {
        INFO ("Mr. Soother child preset: " << sp.id);
        REQUIRE (proc.applyChildPreset (sootherId, sp.id));
        processTestBlock();
    }

    // 3. All 12 Moments
    const auto& moments = vs::allMoments();
    REQUIRE (moments.size() == 12);
    for (const auto& m : moments)
    {
        INFO ("Moment: " << m.id);
        proc.triggerMoment (m.kind);
        processTestBlock();
    }
}

TEST_CASE ("MvsPluginProcessor state round-trip and hostile binary chunk rejection", "[mvs-plugin]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    mvs::MvsPluginProcessor proc;
    proc.prepareToPlay (48000.0, 256);

    proc.setOuterParam (vs::inputTrimDbIndex, 3.5f);
    proc.setOuterParam (vs::macroWarmthIndex, 68.0f);
    proc.setOuterParam (vs::macroAirIndex, 44.0f);
    auto rack = proc.readRackState();
    REQUIRE (! rack.children.empty());
    REQUIRE (proc.setAssignableBinding (1, { rack.children[0].childId, "mix", 0.0f, 100.0f }));

    juce::MemoryBlock state;
    proc.getStateInformation (state);
    REQUIRE (state.getSize() > 0);

    // Restore into a fresh processor instance
    mvs::MvsPluginProcessor restored;
    restored.prepareToPlay (48000.0, 256);
    restored.setStateInformation (state.getData(), static_cast<int> (state.getSize()));

    CHECK (restored.getOuterParam (vs::inputTrimDbIndex) == Approx (3.5f).margin (1.0e-3f));
    CHECK (restored.getOuterParam (vs::macroWarmthIndex) == Approx (68.0f).margin (1.0e-3f));
    CHECK (restored.getOuterParam (vs::macroAirIndex) == Approx (44.0f).margin (1.0e-3f));
    CHECK (restored.getAssignableMap()[1].childId == rack.children[0].childId);
    CHECK (restored.getAssignableMap()[1].paramId == "mix");

    // Hostile binary chunks must preserve existing state untouched
    const std::string garbage = "\x00\xFF\xFEnot-json-at-all";
    restored.setStateInformation (nullptr, 0);
    restored.setStateInformation (garbage.data(), static_cast<int> (garbage.size()));
    restored.setStateInformation (state.getData(), static_cast<int> (state.getSize() / 2)); // truncated
    std::vector<char> oversized (300000, 'A');
    restored.setStateInformation (oversized.data(), static_cast<int> (oversized.size()));

    CHECK (restored.getOuterParam (vs::inputTrimDbIndex) == Approx (3.5f).margin (1.0e-3f));
    CHECK (restored.getOuterParam (vs::macroWarmthIndex) == Approx (68.0f).margin (1.0e-3f));
    CHECK (restored.getOuterParam (vs::macroAirIndex) == Approx (44.0f).margin (1.0e-3f));
}

// =================================================================================================
// [mvs-standalone] MvsStandaloneEngine Safe First Launch, Dry-Take Isolation, Offline WAV Export
// =================================================================================================
TEST_CASE ("MvsStandaloneEngine safe initial state and offline WAV export (16/24/32-bit, tails, metadata)", "[mvs-standalone]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    ScopedTempDir tmp ("standalone");

    mvs::MvsStandaloneEngine engine;
    const auto caps = engine.capabilities();
    CHECK (caps.isStandalone);
    CHECK_FALSE (caps.isPlugin);
    CHECK (caps.canRecordAudio);

    // Safe first-launch state: stopped, monitor off, output muted, no feedback risk
    const auto st0 = engine.standaloneStatus();
    CHECK_FALSE (st0.playing);
    CHECK_FALSE (st0.recording);
    CHECK_FALSE (st0.monitorEnabled);
    CHECK (st0.outputMuted);
    CHECK_FALSE (st0.feedbackRiskWarning);

    // Prepare deterministic dry vocal take (440 Hz) and distinct backing track (1000 Hz)
    const double sr = 48000.0;
    const int takeSamples = 24000; // 0.5 s
    std::vector<float> dryL (static_cast<size_t> (takeSamples)), dryR (static_cast<size_t> (takeSamples));
    fillSine (dryL, 440.0, sr, 0.25f);
    fillSine (dryR, 440.0, sr, 0.25f);

    std::vector<float> backL (static_cast<size_t> (takeSamples)), backR (static_cast<size_t> (takeSamples));
    fillSine (backL, 1000.0, sr, 0.40f);
    fillSine (backR, 1000.0, sr, 0.40f);

    const auto dryTakePath = tmp.root / "dry_vocal.wav";
    const auto backingPath = tmp.root / "backing.wav";
    REQUIRE (writeStereoWav (dryTakePath, dryL, dryR, sr, 24));
    REQUIRE (writeStereoWav (backingPath, backL, backR, sr, 24));
    const std::string originalDryBytes = readRawBytes (dryTakePath);

    std::string err;
    REQUIRE (engine.importTakeFile (dryTakePath, &err));
    REQUIRE (engine.loadBackingTrack (backingPath, &err));
    engine.setOuterParam (vs::macroWarmthIndex, 45.0f);
    engine.setOuterParam (vs::macroSpaceIndex, 35.0f);

    juce::WavAudioFormat wav;

    auto verifyExport = [&] (const mvs::ExportOptions& opts, int expectedBits, int expectedSamples)
    {
        const auto res = engine.exportAudioOffline (opts);
        REQUIRE (res.ok);
        CHECK_FALSE (res.cancelled);
        CHECK (res.metadataVerified);
        CHECK (std::filesystem::exists (opts.outputPath));

        std::unique_ptr<juce::AudioFormatReader> reader (
            wav.createReaderFor (juce::File (opts.outputPath.string()).createInputStream().release(), true));
        REQUIRE (reader != nullptr);
        CHECK (reader->numChannels == 2);
        CHECK (reader->sampleRate == Approx (sr));
        CHECK (static_cast<int> (reader->bitsPerSample) == expectedBits);
        CHECK (static_cast<int> (reader->lengthInSamples) == expectedSamples);
        CHECK (reader->metadataValues.getValue (juce::WavAudioFormat::riffInfoTitle, "").toStdString() == opts.metaTitle);
        CHECK (reader->metadataValues.getValue (juce::WavAudioFormat::riffInfoArtist, "").toStdString() == opts.metaArtist);
        CHECK (reader->metadataValues.getValue (juce::WavAudioFormat::riffInfoSoftware, "").contains (mvs::productName));

        juce::AudioBuffer<float> readBuf (2, static_cast<int> (reader->lengthInSamples));
        REQUIRE (reader->read (&readBuf, 0, readBuf.getNumSamples(), 0, true, true));
        CHECK (bufferAllFinite (readBuf));
        return readBuf;
    };

    // 1. 16-bit PCM with TPDF dither, processed vocal, tails ON (0.5 s)
    mvs::ExportOptions opt16 {};
    opt16.outputPath = tmp.root / "export_16bit.wav";
    opt16.sourceMode = mvs::ExportSourceMode::processedVocal;
    opt16.bitDepth   = mvs::ExportBitDepth::pcm16Dither;
    opt16.includeTail = true;
    opt16.tailSeconds = 0.5;
    opt16.metaTitle  = "Vocal 16-Bit";
    opt16.metaArtist = "Test Singer";
    const auto buf16 = verifyExport (opt16, 16, takeSamples + 24000);
    CHECK (bufferPeakAbs (buf16) > 0.01f);

    // 2. 24-bit PCM, processed vocal, tails OFF
    mvs::ExportOptions opt24 {};
    opt24.outputPath = tmp.root / "export_24bit.wav";
    opt24.sourceMode = mvs::ExportSourceMode::processedVocal;
    opt24.bitDepth   = mvs::ExportBitDepth::pcm24;
    opt24.includeTail = false;
    opt24.metaTitle  = "Vocal 24-Bit";
    opt24.metaArtist = "Test Singer";
    const auto buf24 = verifyExport (opt24, 24, takeSamples);
    CHECK (bufferPeakAbs (buf24) > 0.01f);

    // 3. 32-bit float, vocal + backing mix, tails OFF
    mvs::ExportOptions opt32Mix {};
    opt32Mix.outputPath = tmp.root / "export_32bit_mix.wav";
    opt32Mix.sourceMode = mvs::ExportSourceMode::vocalPlusBacking;
    opt32Mix.bitDepth   = mvs::ExportBitDepth::float32;
    opt32Mix.includeTail = false;
    opt32Mix.metaTitle  = "Vocal Plus Backing";
    opt32Mix.metaArtist = "Test Singer";
    const auto buf32Mix = verifyExport (opt32Mix, 32, takeSamples);

    // 4. Dry vocal export (32-bit float) must contain ZERO backing track and match dry take
    mvs::ExportOptions optDry {};
    optDry.outputPath = tmp.root / "export_dry.wav";
    optDry.sourceMode = mvs::ExportSourceMode::dryVocal;
    optDry.bitDepth   = mvs::ExportBitDepth::float32;
    optDry.includeTail = false;
    optDry.metaTitle  = "Dry Take";
    optDry.metaArtist = "Test Singer";
    const auto bufDry = verifyExport (optDry, 32, takeSamples);

    float dryErr = 0.0f;
    float mixDiff = 0.0f;
    for (int i = 0; i < takeSamples; ++i)
    {
        dryErr  = std::max (dryErr,  std::fabs (bufDry.getSample (0, i) - dryL[static_cast<size_t> (i)]));
        mixDiff = std::max (mixDiff, std::fabs (buf32Mix.getSample (0, i) - bufDry.getSample (0, i)));
    }
    CHECK (dryErr < 1.0e-4f);  // Dry export matches dry take with zero backing/click bleed
    CHECK (mixDiff > 0.05f);   // Mix export clearly contains the backing track + processing

    // Original dry take WAV on disk remains bit-for-bit untouched
    CHECK (readRawBytes (dryTakePath) == originalDryBytes);

    // Session save/load & undo/redo on standalone engine
    const auto sessPath = tmp.root / "standalone.mvsession";
    REQUIRE (engine.saveSession (sessPath, &err));
    REQUIRE (engine.collectCurrentSessionMedia (&err));
    REQUIRE (engine.saveSession (sessPath, &err));

    std::vector<mvs::MissingMediaEntry> missing;
    REQUIRE (engine.loadSession (sessPath, &missing, &err));
    CHECK (missing.empty());
}
