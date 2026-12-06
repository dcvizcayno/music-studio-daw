#include <ms/core/Paths.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms::core;

TEST_CASE ("UTF-8 path round trip keeps non-ASCII names intact", "[core][paths]")
{
    const std::string names[] = {
        "take-01.wav",
        "Canci\xc3\xb3n de amor.wav",           // Spanish accent
        "\xe6\xad\x8c\xe8\xa9\x9e.wav",          // CJK
        "vocals \xf0\x9f\x8e\xa4.wav"            // emoji
    };

    for (const auto& name : names)
    {
        const auto path = pathFromUtf8 (name);
        CHECK (pathToUtf8 (path) == name);
    }
}
