#pragma once

#include <ms/dsp/TranslateProfiles.h>

#include <juce_core/juce_core.h>

#include <array>
#include <string>
#include <vector>

namespace ms::app
{
    /** User-saved Mr Translate preset stored separately from the 8 immutable factory presets. */
    struct TranslateUserPreset
    {
        std::string id;
        std::string name;
        std::string deviceKey = "full_range";
        dsp::TranslateProfile profile {};

        bool operator== (const TranslateUserPreset&) const noexcept = default;
    };

    /** One A/B comparison bank inside Mr Translate preferences. */
    struct TranslateBankState
    {
        std::string deviceKey = "full_range";   ///< stable tile key independent of display order
        std::string presetKey = "full_range";   ///< factory key or "user:<id>"
        dsp::TranslateProfile profile {};

        bool operator== (const TranslateBankState&) const noexcept = default;
    };

    /** Versioned per-machine Mr Translate user preferences (ADR-0200).
        Persisted in app.settings under setup::key::mrTranslateJson.
        Intentionally EXCLUDES live source, Active bypass state, decoded audio, file paths,
        analyzer history, and physical speaker assignments. */
    struct TranslatePreferences
    {
        static constexpr int currentVersion = 1;

        int version = currentVersion;
        int activeBank = 0;   ///< 0 = Bank A, 1 = Bank B
        std::array<TranslateBankState, 2> banks {{
            { "phone", "phone", dsp::translateFactoryPreset (dsp::TranslateFactoryId::phone).profile },
            { "full_range", "full_range", dsp::translateFactoryPreset (dsp::TranslateFactoryId::fullRange).profile }
        }};
        std::vector<TranslateUserPreset> userPresets;

        [[nodiscard]] TranslateBankState& currentBank() noexcept
        {
            return banks[static_cast<std::size_t> (activeBank == 1 ? 1 : 0)];
        }
        [[nodiscard]] const TranslateBankState& currentBank() const noexcept
        {
            return banks[static_cast<std::size_t> (activeBank == 1 ? 1 : 0)];
        }

        /** Copies the active bank into the inactive bank without overwriting the source bank. */
        void copyActiveBankToOther() noexcept
        {
            const std::size_t src = (activeBank == 1) ? 1u : 0u;
            const std::size_t dst = 1u - src;
            banks[dst] = banks[src];
        }

        bool operator== (const TranslatePreferences&) const noexcept = default;
    };

    [[nodiscard]] TranslatePreferences sanitizeTranslatePreferences (TranslatePreferences prefs);
    [[nodiscard]] juce::String serializeTranslatePreferences (const TranslatePreferences& prefs);
    [[nodiscard]] TranslatePreferences parseTranslatePreferences (const juce::String& jsonText);
}
