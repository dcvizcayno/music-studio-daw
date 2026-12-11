#include "ClapPluginHost.h"
#include "JucePluginHost.h"

#include <ms/core/Paths.h>

#include <algorithm>
#include <cctype>

namespace ms::engine
{
    std::unique_ptr<HostedPlugin> loadPluginFile (const std::filesystem::path& file,
                                                  double sampleRate, int blockSize,
                                                  std::string& error, PluginRole prefer)
    {
        auto extension = core::pathToUtf8 (file.extension());
        std::transform (extension.begin(), extension.end(), extension.begin(),
                        [] (unsigned char c) { return static_cast<char> (std::tolower (c)); });

        // A trailing slash on a bundle path gives an empty extension; normalise first.
        if (extension.empty() && file.has_parent_path() && ! file.has_filename())
            return loadPluginFile (file.parent_path(), sampleRate, blockSize, error, prefer);

        if (extension == ".clap")
            return ClapPluginHost::load (file, error, prefer);

        return JucePluginHost::load (juce::File (juce::String::fromUTF8 (core::pathToUtf8 (file).c_str())),
                                     sampleRate, blockSize, error, prefer);
    }
}
