// Stands in for the app's --probe-plugin (ADR-0050) and --plugin-host-worker (ADR-0179)
// child processes in engine tests.
// "--crash" makes it die the way a broken plugin would; "--hang" makes it never answer.
// "--crash-after-blocks <N>" and "--hang-on-process" inject deterministic sandbox faults.
#include <ms/engine/PluginCatalog.h>
#include <ms/engine/PluginSandbox.h>

#include <juce_events/juce_events.h>

#include <chrono>
#include <cstdlib>
#include <thread>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juce;
    juce::String plugin, out, workerPipe, workerFile, workerRole;
    int crashAfterBlocks = 0;
    bool hangOnProcess = false;
    for (int i = 1; i < argc; ++i)
    {
        const juce::String a (argv[i]);
        if (a == "--crash") std::abort();
        if (a == "--hang") std::this_thread::sleep_for (std::chrono::minutes (5));
        if (a == "--probe-plugin" && i + 1 < argc) plugin = argv[++i];
        else if (a == "--probe-out" && i + 1 < argc) out = argv[++i];
        else if (a == "--plugin-host-worker" && i + 1 < argc) workerPipe = argv[++i];
        else if (a == "--plugin-file" && i + 1 < argc) workerFile = argv[++i];
        else if (a == "--role" && i + 1 < argc) workerRole = argv[++i];
        else if (a == "--crash-after-blocks" && i + 1 < argc) crashAfterBlocks = juce::String (argv[++i]).getIntValue();
        else if (a == "--hang-on-process") hangOnProcess = true;
    }
    if (workerPipe.isNotEmpty() && workerFile.isNotEmpty())
    {
        const auto role = workerRole.equalsIgnoreCase ("effect")
                              ? ms::engine::PluginRole::effect
                              : ms::engine::PluginRole::instrument;
        return ms::engine::runPluginHostWorker (workerPipe, juce::File (workerFile), role, crashAfterBlocks, hangOnProcess);
    }
    if (plugin.isEmpty() || out.isEmpty())
        return 2;
    const auto entry = ms::engine::probePluginHere (juce::File (plugin));
    return juce::File (out).replaceWithText (ms::engine::probeAnswer (entry)) ? 0 : 3;
}
