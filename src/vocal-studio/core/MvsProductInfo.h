#pragma once

#include <ms/dsp/MrVocalStudio.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ms::mvs
{
    inline constexpr const char* productName        = "Mr. Vocal Studio";
    inline constexpr const char* publisherName      = "Danyel OZ";
    inline constexpr const char* standaloneBundleId = "com.danyeloz.mrvocalstudio";
    inline constexpr const char* vst3BundleId       = "com.danyeloz.mrvocalstudio.vst3";
    inline constexpr const char* auBundleId         = "com.danyeloz.mrvocalstudio.au";
    inline constexpr const char* manufacturerCode   = "Dnoz";
    inline constexpr const char* pluginCode         = "Mvst";
    inline constexpr const char* auMainType         = "aumf";

    inline constexpr int outerParamCount         = ms::dsp::mrVocalStudio::paramCount; // 30
    inline constexpr int globalBypassParamIndex  = 30;
    inline constexpr int momentTriggerParamIndex = 31;
    inline constexpr int assignSlotBaseIndex     = 32;
    inline constexpr int assignSlotCount         = 16;
    inline constexpr int totalPluginParamCount   = 48;

    inline constexpr int presetSchemaVersion     = 1;
    inline constexpr int sessionSchemaVersion    = 1;
    inline constexpr int pluginStateSchemaVersion = 1;

    // Auto-generated in MvsBuildId.cpp by cmake/GenerateMvsBuildId.cmake
    [[nodiscard]] const char* productVersionString() noexcept;
    [[nodiscard]] const char* buildId() noexcept;
    [[nodiscard]] int buildNumberValue() noexcept;
    [[nodiscard]] int buildAttemptValue() noexcept;
    [[nodiscard]] const char* buildKindString() noexcept;
    [[nodiscard]] const char* buildTimestampString() noexcept;
    [[nodiscard]] const char* buildCommitString() noexcept;

    enum class ParamKind : int
    {
        outer = 0,
        globalBypass,
        momentTrigger,
        assignableSlot
    };

    struct PluginParamDescriptor
    {
        int index = 0;
        ParamKind kind = ParamKind::outer;
        std::string id;
        std::string name;
        std::string unit;
        float minValue = 0.0f;
        float maxValue = 1.0f;
        float defaultValue = 0.0f;
        bool logarithmic = false;
        bool toggle = false;
        std::string choices;
    };

    /** Persistent binding for one of the 16 assignable host automation slots. */
    struct AssignableBinding
    {
        std::string childId;
        std::string paramId;
        float minValue = 0.0f;
        float maxValue = 1.0f;

        [[nodiscard]] bool isBound() const noexcept { return ! childId.empty() && ! paramId.empty(); }
        bool operator== (const AssignableBinding&) const = default;
    };

    using AssignableMap = std::array<AssignableBinding, assignSlotCount>;

    /** Frozen 48-parameter manifest descriptor table for Mr. Vocal Studio Desktop Edition. */
    [[nodiscard]] const std::array<PluginParamDescriptor, totalPluginParamCount>& frozenParamManifest();
    [[nodiscard]] int findFrozenParamIndex (std::string_view id) noexcept;
}
