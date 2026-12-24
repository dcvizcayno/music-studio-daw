// Offline render for the Mr Air listening test. Raw interleaved stereo float32 in and out.
//   ms_mr_air_audition in.f32 out.f32 rate presence air smooth trimDb fixed|hold|harm
#include <ms/dsp/MrAir.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

int main (int argc, char** argv)
{
    if (argc != 9)
    {
        std::fputs ("usage: in.f32 out.f32 rate presence air smooth trimDb fixed|hold|harm\n", stderr);
        return 2;
    }
    using namespace ms::dsp::mrAir;
    const std::string mode = argv[8];
    if (mode != "fixed" && mode != "hold" && mode != "harm")
        return 2;
    const auto number = [&] (int i) { return static_cast<float> (std::atof (argv[i])); };
    const Settings s { number (4), number (5), number (6), number (7),
                       mode == "fixed" ? Voice::fixedLift : mode == "hold" ? Voice::holdBack : Voice::harmonics };

    std::ifstream in (argv[1], std::ios::binary | std::ios::ate);
    if (! in)
        return 1;
    std::vector<float> data (static_cast<size_t> (in.tellg()) / sizeof (float));
    in.seekg (0);
    in.read (reinterpret_cast<char*> (data.data()), static_cast<std::streamsize> (data.size() * sizeof (float)));

    Engine engine;
    engine.prepare (std::atof (argv[3]));
    std::vector<float> l (512), r (512);
    double heldP = 0.0, heldA = 0.0;
    int blocks = 0;
    const auto frames = data.size() / 2;
    for (size_t pos = 0; pos < frames; pos += 512)
    {
        const auto n = std::min<size_t> (512, frames - pos);
        for (size_t i = 0; i < n; ++i) { l[i] = data[2 * (pos + i)]; r[i] = data[2 * (pos + i) + 1]; }
        engine.process (l.data(), r.data(), static_cast<int> (n), s);
        for (size_t i = 0; i < n; ++i) { data[2 * (pos + i)] = l[i]; data[2 * (pos + i) + 1] = r[i]; }
        heldP += static_cast<double> (engine.presenceHeld());
        heldA += static_cast<double> (engine.airHeld());
        ++blocks;
    }
    std::ofstream out (argv[2], std::ios::binary);
    out.write (reinterpret_cast<const char*> (data.data()), static_cast<std::streamsize> (data.size() * sizeof (float)));
    std::printf ("%.3f %.3f\n", heldP / std::max (1, blocks), heldA / std::max (1, blocks));
    return out ? 0 : 1;
}
