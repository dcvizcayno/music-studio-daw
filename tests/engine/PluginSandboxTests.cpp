#include <ms/core/Paths.h>
#include <ms/engine/PluginPolicy.h>
#include <ms/engine/PluginSandbox.h>
#include <ms/engine/ProjectPlayer.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace ms;
using namespace ms::engine;

namespace
{
    constexpr double kSampleRate = 48000.0;
    constexpr int kBlockSize = 256;

    std::filesystem::path clapFixturePath()
    {
        return core::pathFromUtf8 (MS_TEST_CLAP_PLUGIN);
    }

    juce::File helperExecutable()
    {
        return juce::File (MS_PROBE_HELPER);
    }

    float computeRms (const float* data, size_t count)
    {
        double sum = 0.0;
        for (size_t i = 0; i < count; ++i)
            sum += static_cast<double> (data[i]) * static_cast<double> (data[i]);
        return count > 0 ? static_cast<float> (std::sqrt (sum / static_cast<double> (count))) : 0.0f;
    }

    bool allExactZero (const std::vector<float>& buf)
    {
        return std::all_of (buf.begin(), buf.end(), [] (float s) { return s == 0.0f; });
    }

    std::vector<std::uint8_t> makeClapLevelState (float level)
    {
        std::vector<std::uint8_t> bytes { 'M', 'S', 'v', '1', 0, 0, 0, 0 };
        std::memcpy (bytes.data() + 4, &level, sizeof (float));
        return bytes;
    }
}

TEST_CASE ("Sandboxed CLAP plugin synthesizes audio, updates params, round-trips state and reports CPU", "[p2-5][plugins][sandbox]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    std::string error;
    std::atomic<int> crashCount { 0 };

    auto plugin = loadPluginFileSandboxed (
        helperExecutable(),
        clapFixturePath(),
        kSampleRate,
        kBlockSize,
        error,
        PluginRole::instrument,
        [&] (const std::string&) { ++crashCount; });
    INFO (error);
    REQUIRE (plugin != nullptr);
    CHECK_FALSE (plugin->hasCrashed());
    CHECK (crashCount.load() == 0);

    const auto info = plugin->info();
    CHECK (info.name == "MS Test Sine");
    CHECK (info.format == "CLAP");
    CHECK (info.isInstrument);
    CHECK_FALSE (info.hasEditor);
    CHECK (plugin->createEditor() == nullptr);

    // Parameter discovery and initial value.
    const auto params = plugin->parameters();
    REQUIRE (! params.empty());
    int gainIndex = -1;
    for (size_t i = 0; i < params.size(); ++i)
        if (juce::String (params[i].name).equalsIgnoreCase ("Gain"))
            gainIndex = static_cast<int> (i);
    REQUIRE (gainIndex >= 0);
    CHECK (std::abs (plugin->parameterValue (gainIndex) - 0.5f) < 1.0e-3f);

    REQUIRE (plugin->prepare (kSampleRate, kBlockSize, error));
    CHECK (plugin->takesNoteExpressions());

    // Render stereo sine note with transport metadata.
    HostTransport transport;
    transport.playing = true;
    transport.bpm = 128.0;
    transport.beat = 1.5;
    transport.seconds = 0.703125;
    transport.samples = 33750;
    plugin->setTransport (transport);

    std::vector<float> left (kBlockSize, 0.0f);
    std::vector<float> right (kBlockSize, 0.0f);
    float* channels[2] { left.data(), right.data() };

    juce::MidiBuffer noteOn;
    noteOn.addEvent (juce::MidiMessage::noteOn (1, 69, static_cast<juce::uint8> (100)), 0);
    const juce::MidiBuffer emptyMidi;

    std::vector<float> normalSamples;
    for (int b = 0; b < 8; ++b)
    {
        std::fill (left.begin(), left.end(), 0.0f);
        std::fill (right.begin(), right.end(), 0.0f);
        plugin->process (channels, 2, kBlockSize, b == 0 ? noteOn : emptyMidi);
        normalSamples.insert (normalSamples.end(), left.begin(), left.end());
    }
    const float normalRms = computeRms (normalSamples.data(), normalSamples.size());
    CHECK (normalRms > 0.30f);
    CHECK (plugin->lastProcessCpuMicros() >= 0);
    CHECK_FALSE (plugin->hasCrashed());

    // Parameter update takes effect on subsequent audio blocks and reads back via getParam.
    plugin->setParameter (gainIndex, 0.25f);
    std::vector<float> quietSamples;
    for (int b = 0; b < 8; ++b)
    {
        std::fill (left.begin(), left.end(), 0.0f);
        std::fill (right.begin(), right.end(), 0.0f);
        plugin->process (channels, 2, kBlockSize, emptyMidi);
        if (b >= 1)
            quietSamples.insert (quietSamples.end(), left.begin(), left.end());
    }
    const float quietRms = computeRms (quietSamples.data(), quietSamples.size());
    CHECK (std::abs (quietRms / normalRms - 0.5f) < 0.05f);
    CHECK (std::abs (plugin->parameterValue (gainIndex) - 0.25f) < 1.0e-3f);

    // Note off produces silence.
    juce::MidiBuffer noteOff;
    noteOff.addEvent (juce::MidiMessage::noteOff (1, 69), 0);
    std::fill (left.begin(), left.end(), 0.0f);
    std::fill (right.begin(), right.end(), 0.0f);
    plugin->process (channels, 2, kBlockSize, noteOff);
    CHECK (computeRms (left.data(), left.size()) < 1.0e-5f);

    // State save/load round-trip into a fresh sandboxed worker.
    std::vector<std::uint8_t> saved;
    REQUIRE (plugin->saveState (saved));
    CHECK (saved == makeClapLevelState (0.5f));

    auto other = loadPluginFileSandboxed (helperExecutable(), clapFixturePath(), kSampleRate, kBlockSize, error);
    INFO (error);
    REQUIRE (other != nullptr);
    REQUIRE (other->loadState (makeClapLevelState (0.25f)));
    std::vector<std::uint8_t> reloadedState;
    REQUIRE (other->saveState (reloadedState));
    CHECK (reloadedState == makeClapLevelState (0.25f));
    CHECK_FALSE (other->loadState ({ 'b', 'a', 'd' }));

    plugin->release();
    CHECK (crashCount.load() == 0);
}

TEST_CASE ("Sandboxed worker mid-stream crash outputs clean silence and fires onCrash once", "[p2-5][plugins][sandbox][crash]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    std::string error;
    std::atomic<int> crashCount { 0 };
    std::string lastReason;

    juce::StringArray faultArgs;
    faultArgs.add ("--crash-after-blocks");
    faultArgs.add ("2");

    auto plugin = loadPluginFileSandboxed (
        helperExecutable(),
        clapFixturePath(),
        kSampleRate,
        kBlockSize,
        error,
        PluginRole::instrument,
        [&] (const std::string& reason)
        {
            lastReason = reason;
            ++crashCount;
        },
        faultArgs,
        500);
    INFO (error);
    REQUIRE (plugin != nullptr);
    REQUIRE (plugin->prepare (kSampleRate, kBlockSize, error));
    CHECK (plugin->takesNoteExpressions());

    std::vector<float> left (kBlockSize, 0.0f);
    std::vector<float> right (kBlockSize, 0.0f);
    float* channels[2] { left.data(), right.data() };

    juce::MidiBuffer noteOn;
    noteOn.addEvent (juce::MidiMessage::noteOn (1, 69, static_cast<juce::uint8> (100)), 0);
    const juce::MidiBuffer emptyMidi;

    // Blocks 1 and 2 succeed with non-zero audio.
    plugin->process (channels, 2, kBlockSize, noteOn);
    CHECK (computeRms (left.data(), left.size()) > 0.25f);
    CHECK_FALSE (plugin->hasCrashed());

    std::fill (left.begin(), left.end(), 0.0f);
    std::fill (right.begin(), right.end(), 0.0f);
    plugin->process (channels, 2, kBlockSize, emptyMidi);
    CHECK (computeRms (left.data(), left.size()) > 0.25f);
    CHECK_FALSE (plugin->hasCrashed());
    CHECK (crashCount.load() == 0);

    // Block 3 triggers the injected worker crash: host outputs clean silence and latches crashed.
    std::fill (left.begin(), left.end(), 1.0f);
    std::fill (right.begin(), right.end(), -1.0f);
    plugin->process (channels, 2, kBlockSize, emptyMidi);
    CHECK (allExactZero (left));
    CHECK (allExactZero (right));
    CHECK (plugin->hasCrashed());
    CHECK (crashCount.load() == 1);
    CHECK_FALSE (lastReason.empty());
    CHECK_FALSE (plugin->crashReason().empty());

    // Subsequent blocks remain silent immediately and do not re-trigger onCrash.
    for (int i = 0; i < 4; ++i)
    {
        std::fill (left.begin(), left.end(), 0.75f);
        std::fill (right.begin(), right.end(), -0.75f);
        plugin->process (channels, 2, kBlockSize, emptyMidi);
        CHECK (allExactZero (left));
        CHECK (allExactZero (right));
    }
    CHECK (crashCount.load() == 1);
}

TEST_CASE ("Sandboxed worker hang hits bounded watchdog timeout, silences audio and kills worker", "[p2-5][plugins][sandbox][watchdog]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    std::string error;
    std::atomic<int> crashCount { 0 };
    std::string lastReason;

    juce::StringArray hangArgs;
    hangArgs.add ("--hang-on-process");

    constexpr int watchdogMs = 200;
    auto plugin = loadPluginFileSandboxed (
        helperExecutable(),
        clapFixturePath(),
        kSampleRate,
        kBlockSize,
        error,
        PluginRole::instrument,
        [&] (const std::string& reason)
        {
            lastReason = reason;
            ++crashCount;
        },
        hangArgs,
        watchdogMs);
    INFO (error);
    REQUIRE (plugin != nullptr);
    REQUIRE (plugin->prepare (kSampleRate, kBlockSize, error));
    CHECK (plugin->takesNoteExpressions());

    std::vector<float> left (kBlockSize, 0.5f);
    std::vector<float> right (kBlockSize, -0.5f);
    float* channels[2] { left.data(), right.data() };
    const juce::MidiBuffer emptyMidi;

    const auto t0 = std::chrono::steady_clock::now();
    plugin->process (channels, 2, kBlockSize, emptyMidi);
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds> (
        std::chrono::steady_clock::now() - t0).count();

    INFO ("watchdog elapsed ms: " << elapsedMs);
    CHECK (elapsedMs >= watchdogMs - 50);
    CHECK (elapsedMs < 4000);
    CHECK (allExactZero (left));
    CHECK (allExactZero (right));
    CHECK (plugin->hasCrashed());
    CHECK (crashCount.load() == 1);
    CHECK_FALSE (lastReason.empty());

    // Hung worker must have been terminated by the watchdog.
    for (int attempt = 0; attempt < 50 && plugin->isWorkerRunning(); ++attempt)
        std::this_thread::sleep_for (std::chrono::milliseconds (20));
    CHECK_FALSE (plugin->isWorkerRunning());

    // Subsequent blocks return clean silence immediately without blocking.
    std::fill (left.begin(), left.end(), 1.0f);
    std::fill (right.begin(), right.end(), 1.0f);
    const auto t1 = std::chrono::steady_clock::now();
    plugin->process (channels, 2, kBlockSize, emptyMidi);
    const auto fastMs = std::chrono::duration_cast<std::chrono::milliseconds> (
        std::chrono::steady_clock::now() - t1).count();
    CHECK (fastMs < 50);
    CHECK (allExactZero (left));
    CHECK (allExactZero (right));
    CHECK (crashCount.load() == 1);
}

TEST_CASE ("PluginPolicy persists sandboxThirdParty and ProjectPlayer hosts sandboxed plugins", "[p2-5][plugins][sandbox][policy]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("ms_sandbox_policy_" + juce::Uuid().toString().substring (0, 10));
    tempDir.createDirectory();
    const juce::ScopeGuard cleanup { [&] { tempDir.deleteRecursively(); } };

    // 1. Default false, persists true in plugin-policy.json, propagates to PluginLoadPolicy.
    PluginPolicy pol;
    CHECK_FALSE (pol.sandboxThirdParty);
    CHECK_FALSE (pol.makeLoadPolicy().sandboxThirdParty);

    pol.sandboxThirdParty = true;
    const auto policyFile = tempDir.getChildFile ("plugin-policy.json");
    REQUIRE (pol.save (policyFile).wasOk());

    PluginPolicy reloaded;
    REQUIRE (reloaded.load (policyFile).wasOk());
    CHECK (reloaded.sandboxThirdParty);
    CHECK (reloaded.makeLoadPolicy().sandboxThirdParty);

    // 2. ProjectPlayer loads third-party plugin through SandboxedHostedPlugin when enabled.
    model::Project project;
    project.bpm = 120.0;
    const auto instId = project.addInstrument ("Sandboxed Test Sine", model::InstrumentKind::plugin, MS_TEST_CLAP_PLUGIN);
    REQUIRE (instId != model::invalidId);
    auto* inst = project.findInstrument (instId);
    REQUIRE (inst != nullptr);
    inst->mixerChannel = 1;

    const auto patId = project.addPattern ("Pat 1");
    model::Note n;
    n.key = 69;
    n.startBeat = 0.0;
    n.lengthBeats = 2.0;
    n.velocity = 0.8f;
    project.addNote (patId, instId, n);

    const auto trackId = project.addTrack ("Track 1", model::TrackKind::midi);
    project.addPatternClip (trackId, patId, 0.0);

    ProjectPlayer player;
    auto loadPolicy = reloaded.makeLoadPolicy (false, "Sandbox Test Song");
    loadPolicy.sandboxHelperExe = helperExecutable();
    player.setPluginLoadPolicy (loadPolicy);
    player.prepare (kSampleRate, kBlockSize);
    player.setProject (project);
    REQUIRE (player.problems().empty());

    auto* hosted = player.instrumentPlugin (instId);
    REQUIRE (hosted != nullptr);
    auto* sandboxed = dynamic_cast<SandboxedHostedPlugin*> (hosted);
    REQUIRE (sandboxed != nullptr);
    CHECK_FALSE (sandboxed->hasCrashed());

    player.play();
    std::vector<float> outL (kBlockSize, 0.0f);
    std::vector<float> outR (kBlockSize, 0.0f);
    float* outs[2] { outL.data(), outR.data() };
    const juce::MidiBuffer emptyMidi;

    float maxRms = 0.0f;
    for (int b = 0; b < 8; ++b)
    {
        std::fill (outL.begin(), outL.end(), 0.0f);
        std::fill (outR.begin(), outR.end(), 0.0f);
        player.process (outs, 2, kBlockSize, emptyMidi);
        maxRms = std::max (maxRms, computeRms (outL.data(), outL.size()));
    }
    CHECK (maxRms > 0.1f);
    player.release();
}
