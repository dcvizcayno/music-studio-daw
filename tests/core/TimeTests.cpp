#include <ms/core/Time.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace ms::core;

TEST_CASE ("Sample and time conversions", "[core][time]")
{
    CHECK (samplesToSeconds (48000, 48000.0) == Catch::Approx (1.0));
    CHECK (samplesToMilliseconds (480, 48000.0) == Catch::Approx (10.0));
    CHECK (secondsToSamples (0.5, 44100.0) == 22050);
    CHECK (secondsToSamples (1.0 / 3.0, 48000.0) == 16000);

    SECTION ("invalid sample rate is safe")
    {
        CHECK (samplesToSeconds (1000, 0.0) == 0.0);
    }

    SECTION ("64-bit positions do not overflow for long sessions")
    {
        const SamplePosition tenHoursAt192k = secondsToSamples (10.0 * 3600.0, 192000.0);
        CHECK (tenHoursAt192k == 6'912'000'000LL);
        CHECK (samplesToSeconds (tenHoursAt192k, 192000.0) == Catch::Approx (36000.0));
    }
}

TEST_CASE ("Tempo conversions", "[core][time]")
{
    CHECK (secondsPerBeat (120.0) == Catch::Approx (0.5));
    CHECK (beatsToSeconds (4.0, 90.0) == Catch::Approx (8.0 / 3.0));
    CHECK (secondsToBeats (2.0, 120.0) == Catch::Approx (4.0));
    CHECK (secondsPerBeat (0.0) == 0.0);
}
