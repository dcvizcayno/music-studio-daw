#include "TranslatePreferences.h"

#include <algorithm>

namespace ms::app
{
    namespace
    {
        std::string sanitizeDeviceKey (const std::string& key)
        {
            if (const auto* f = dsp::findTranslateFactoryPreset (key))
                return f->key;
            return "full_range";
        }

        juce::var profileToVar (const dsp::TranslateProfile& raw)
        {
            const auto p = dsp::sanitizeTranslateProfile (raw);
            auto* obj = new juce::DynamicObject();
            obj->setProperty ("lowCutHz", static_cast<double> (p.lowCutHz));
            obj->setProperty ("highCutHz", static_cast<double> (p.highCutHz));
            obj->setProperty ("widthPct", static_cast<double> (p.widthPct));
            obj->setProperty ("mono", p.mono);
            obj->setProperty ("bassDb", static_cast<double> (p.bassDb));
            obj->setProperty ("presenceDb", static_cast<double> (p.presenceDb));
            obj->setProperty ("airDb", static_cast<double> (p.airDb));
            obj->setProperty ("levelDb", static_cast<double> (p.levelDb));
            obj->setProperty ("matchLevels", p.matchLevels);
            return juce::var (obj);
        }

        dsp::TranslateProfile profileFromVar (const juce::var& v, const dsp::TranslateProfile& fallback)
        {
            auto* obj = v.getDynamicObject();
            if (obj == nullptr)
                return dsp::sanitizeTranslateProfile (fallback);

            auto num = [obj] (const char* k, float def) -> float
            {
                const auto prop = obj->getProperty (k);
                return (prop.isInt() || prop.isInt64() || prop.isDouble())
                           ? static_cast<float> (static_cast<double> (prop))
                           : def;
            };
            auto flg = [obj] (const char* k, bool def) -> bool
            {
                const auto prop = obj->getProperty (k);
                return prop.isBool() ? static_cast<bool> (prop) : def;
            };

            dsp::TranslateProfile p = fallback;
            p.lowCutHz = num ("lowCutHz", fallback.lowCutHz);
            p.highCutHz = num ("highCutHz", fallback.highCutHz);
            p.widthPct = num ("widthPct", fallback.widthPct);
            p.mono = flg ("mono", fallback.mono);
            p.bassDb = num ("bassDb", fallback.bassDb);
            p.presenceDb = num ("presenceDb", fallback.presenceDb);
            p.airDb = num ("airDb", fallback.airDb);
            p.levelDb = num ("levelDb", fallback.levelDb);
            p.matchLevels = flg ("matchLevels", fallback.matchLevels);
            return dsp::sanitizeTranslateProfile (p);
        }

        juce::var bankToVar (const TranslateBankState& bank)
        {
            auto* obj = new juce::DynamicObject();
            obj->setProperty ("deviceKey", juce::String::fromUTF8 (sanitizeDeviceKey (bank.deviceKey).c_str()));
            obj->setProperty ("presetKey", juce::String::fromUTF8 (bank.presetKey.c_str()));
            obj->setProperty ("profile", profileToVar (bank.profile));
            return juce::var (obj);
        }

        TranslateBankState bankFromVar (const juce::var& v, const TranslateBankState& fallback)
        {
            auto* obj = v.getDynamicObject();
            if (obj == nullptr)
                return fallback;

            TranslateBankState b = fallback;
            if (const auto dk = obj->getProperty ("deviceKey"); dk.isString())
                b.deviceKey = sanitizeDeviceKey (dk.toString().toStdString());
            if (const auto pk = obj->getProperty ("presetKey"); pk.isString())
            {
                const auto raw = pk.toString().trim().toStdString();
                if (! raw.empty())
                    b.presetKey = raw;
            }
            b.profile = profileFromVar (obj->getProperty ("profile"), fallback.profile);
            return b;
        }
    }

    TranslatePreferences sanitizeTranslatePreferences (TranslatePreferences prefs)
    {
        prefs.version = TranslatePreferences::currentVersion;
        prefs.activeBank = (prefs.activeBank == 1) ? 1 : 0;

        // Deduplicate and sanitize user presets (bounded to 128 entries).
        std::vector<TranslateUserPreset> cleanPresets;
        cleanPresets.reserve (std::min<std::size_t> (prefs.userPresets.size(), 128u));
        for (auto& up : prefs.userPresets)
        {
            if (cleanPresets.size() >= 128u)
                break;
            auto id = juce::String::fromUTF8 (up.id.c_str()).trim().toStdString();
            auto name = juce::String::fromUTF8 (up.name.c_str()).trim().toStdString();
            if (id.empty() || name.empty())
                continue;
            const bool dup = std::any_of (cleanPresets.begin(), cleanPresets.end(),
                                          [&id] (const auto& existing) { return existing.id == id; });
            if (dup)
                continue;
            up.id = std::move (id);
            up.name = std::move (name);
            up.deviceKey = sanitizeDeviceKey (up.deviceKey);
            up.profile = dsp::sanitizeTranslateProfile (up.profile);
            cleanPresets.push_back (std::move (up));
        }
        prefs.userPresets = std::move (cleanPresets);

        for (auto& bank : prefs.banks)
        {
            bank.deviceKey = sanitizeDeviceKey (bank.deviceKey);
            bank.profile = dsp::sanitizeTranslateProfile (bank.profile);
            if (bank.presetKey.empty())
                bank.presetKey = bank.deviceKey;
        }
        return prefs;
    }

    juce::String serializeTranslatePreferences (const TranslatePreferences& rawPrefs)
    {
        const auto prefs = sanitizeTranslatePreferences (rawPrefs);
        auto* root = new juce::DynamicObject();
        root->setProperty ("version", prefs.version);
        root->setProperty ("activeBank", prefs.activeBank);

        juce::Array<juce::var> banksArr;
        banksArr.add (bankToVar (prefs.banks[0]));
        banksArr.add (bankToVar (prefs.banks[1]));
        root->setProperty ("banks", juce::var (banksArr));

        juce::Array<juce::var> presetsArr;
        for (const auto& up : prefs.userPresets)
        {
            auto* obj = new juce::DynamicObject();
            obj->setProperty ("id", juce::String::fromUTF8 (up.id.c_str()));
            obj->setProperty ("name", juce::String::fromUTF8 (up.name.c_str()));
            obj->setProperty ("deviceKey", juce::String::fromUTF8 (up.deviceKey.c_str()));
            obj->setProperty ("profile", profileToVar (up.profile));
            presetsArr.add (juce::var (obj));
        }
        root->setProperty ("userPresets", juce::var (presetsArr));

        return juce::JSON::toString (juce::var (root), true);
    }

    TranslatePreferences parseTranslatePreferences (const juce::String& jsonText)
    {
        TranslatePreferences out;
        if (jsonText.isEmpty())
            return out;

        const auto parsed = juce::JSON::parse (jsonText);
        auto* root = parsed.getDynamicObject();
        if (root == nullptr)
            return out;

        if (const auto ab = root->getProperty ("activeBank"); ab.isInt() || ab.isInt64() || ab.isDouble())
            out.activeBank = (static_cast<int> (ab) == 1) ? 1 : 0;

        if (const auto* banksArr = root->getProperty ("banks").getArray())
        {
            if (banksArr->size() >= 1)
                out.banks[0] = bankFromVar ((*banksArr)[0], out.banks[0]);
            if (banksArr->size() >= 2)
                out.banks[1] = bankFromVar ((*banksArr)[1], out.banks[1]);
        }

        if (const auto* presetsArr = root->getProperty ("userPresets").getArray())
        {
            for (const auto& item : *presetsArr)
            {
                auto* obj = item.getDynamicObject();
                if (obj == nullptr)
                    continue;
                TranslateUserPreset up;
                if (const auto id = obj->getProperty ("id"); id.isString())
                    up.id = id.toString().toStdString();
                if (const auto name = obj->getProperty ("name"); name.isString())
                    up.name = name.toString().toStdString();
                if (const auto dk = obj->getProperty ("deviceKey"); dk.isString())
                    up.deviceKey = dk.toString().toStdString();
                up.profile = profileFromVar (obj->getProperty ("profile"), dsp::TranslateProfile {});
                out.userPresets.push_back (std::move (up));
            }
        }

        return sanitizeTranslatePreferences (std::move (out));
    }
}
