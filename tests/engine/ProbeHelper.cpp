// Stands in for the app's --probe-plugin mode in the plugin catalog tests (ADR-0050).
// "--crash" makes it die the way a broken plugin would; "--hang" makes it never answer.
#include <ms/engine/PluginCatalog.h>

#include <juce_events/juce_events.h>

#include <cstdlib>
#include <thread>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juce;
    juce::String plugin, out;
    for (int i = 1; i < argc; ++i)
    {
        const juce::String a (argv[i]);
        if (a == "--crash") std::abort();
        if (a == "--hang") std::this_thread::sleep_for (std::chrono::minutes (5));
        if (a == "--probe-plugin" && i + 1 < argc) plugin = argv[++i];
        else if (a == "--probe-out" && i + 1 < argc) out = argv[++i];
    }
    if (plugin.isEmpty() || out.isEmpty())
        return 2;
    const auto entry = ms::engine::probePluginHere (juce::File (plugin));
    return juce::File (out).replaceWithText (ms::engine::probeAnswer (entry)) ? 0 : 3;
}
