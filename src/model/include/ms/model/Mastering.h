#pragma once

#include <ms/model/Project.h>

#include <array>
#include <string>
#include <vector>

/** The Master tab (ADR-0078): what a measured master says about each mastering step, and the
    versions a song can be exported as. Pure model code: the app measures the audio and passes
    the numbers in, so every rule here is testable without rendering. */
namespace ms::model::mastering
{
    /** Seven bands, low to high, matching the band1..band7 colour tokens. */
    inline constexpr int bandCount = 7;
    struct BandEdge
    {
        const char* name = "";
        double lowHz = 0.0, highHz = 0.0;
    };
    [[nodiscard]] const std::array<BandEdge, bandCount>& bands() noexcept;

    /** Measurements of a render (the song through the master chain, or a reference file). */
    struct Measure
    {
        bool valid = false;
        double seconds = 0.0;
        float integratedLufs = -70.0f;
        float truePeakDbtp = -120.0f;
        float samplePeakDbfs = -120.0f;
        float loudnessRange = 0.0f;            ///< LU
        float preMasterPeakDbfs = -120.0f;     ///< the mix before the master's effects; -120 when not measured
        float lowMonoShare = 1.0f;             ///< energy below 120 Hz that is mono (mid), 0..1
        float monoLossDb = 0.0f;               ///< how much quieter the mono sum is
        float endLevelDbfs = -120.0f;          ///< the last 50 ms of the render, tail included
        std::vector<float> shortTerm;          ///< short-term loudness (LUFS), one value a second
        std::array<float, bandCount> bandDb {};  ///< each band's level relative to the whole, dB

        /** Peak to loudness ratio (true peak minus integrated loudness), dB. */
        [[nodiscard]] float plr() const noexcept { return truePeakDbtp - integratedLufs; }
    };

    enum class Status { ok, warn, fail, manual, notMeasured };

    struct Check
    {
        std::string id;
        std::string step;     ///< the Mastering guide step it belongs to: correct, control, limit, measure, verify
        std::string title;
        std::string detail;   ///< plain words: what was found and what to do
        Status status = Status::notMeasured;
    };

    /** Checks for the Master tab, in step order. Song-only checks (the limiter slot) work
        without a measure; audio checks say "not measured" until one is given. */
    [[nodiscard]] std::vector<Check> checks (const Project&, const Measure&, float targetLufs, float ceilingDbtp);

    /** Gain (dB) that plays the reference as loud as the master, clamped to -24..+12 dB.
        0 when either measure is missing. */
    [[nodiscard]] float matchGainDb (const Measure& master, const Measure& reference) noexcept;

    enum class Version { main, instrumental, acappella, forMastering };
    struct VersionInfo
    {
        Version version = Version::main;
        const char* id = "";
        const char* name = "";
        const char* description = "";
        const char* suffix = "";   ///< added to the file name
    };
    [[nodiscard]] const std::array<VersionInfo, 4>& versions() noexcept;

    /** True for the lead and backing vocal roles. */
    [[nodiscard]] bool isVocalChannel (const Project&, int channel);

    /** The song as that version plays: instrumental mutes vocal channels and tracks named as
        vocals, a cappella solos the vocal channels (their buses still play), main and
        "for mastering" leave the song as it is (for mastering is exported without the master's
        effects). Returns false, with a reason, when the song has no vocals to take out or keep. */
    bool makeVersion (Project&, Version, std::string& why);
}
