#include "EffectPresets.h"

#include <algorithm>
#include <cmath>

namespace ms::app::effectPresets
{
    juce::File folderFor (const juce::File& libraryFolder, dsp::EffectType type)
    {
        return libraryFolder.getChildFile ("Presets").getChildFile (dsp::displayName (type));
    }

    juce::File legacyFolderFor (const juce::File& libraryFolder, dsp::EffectType type)
    {
        const char* oldName = nullptr;
        switch (type)
        {
            case dsp::EffectType::eq:              oldName = "EQ"; break;
            case dsp::EffectType::compressor:      oldName = "Compressor"; break;
            case dsp::EffectType::gate:            oldName = "Gate"; break;
            case dsp::EffectType::limiter:         oldName = "Limiter"; break;
            case dsp::EffectType::reverb:          oldName = "Reverb"; break;
            case dsp::EffectType::delay:           oldName = "Delay"; break;
            case dsp::EffectType::chorus:          oldName = "Chorus"; break;
            case dsp::EffectType::saturator:       oldName = "Saturator"; break;
            case dsp::EffectType::filter:          oldName = "Low-pass filter"; break;
            case dsp::EffectType::phaser:          oldName = "Phaser"; break;
            case dsp::EffectType::pitchShift:      oldName = "Pitch shifter"; break;
            case dsp::EffectType::studioEq:        oldName = "Studio EQ"; break;
            case dsp::EffectType::deEsser:         oldName = "De-esser"; break;
            case dsp::EffectType::transientShaper: oldName = "Transient shaper"; break;
            case dsp::EffectType::softClipper:     oldName = "Soft clipper"; break;
            case dsp::EffectType::fetCompressor:   oldName = "FET compressor"; break;
            case dsp::EffectType::optoLeveler:     oldName = "Opto leveler"; break;
            case dsp::EffectType::spaceReverb:     oldName = "Space reverb"; break;
            case dsp::EffectType::echoDelay:       oldName = "Echo delay"; break;
            case dsp::EffectType::mrToneEq:        oldName = "MrTone EQ"; break;
            case dsp::EffectType::mrAutoPitch:     oldName = "Mr AutoPitch"; break;
            default: break;
        }
        return oldName != nullptr ? libraryFolder.getChildFile ("Presets").getChildFile (oldName) : juce::File();
    }

    juce::String toJson (const UserPreset& p)
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("format", "mseffect");
        root->setProperty ("version", 1);
        root->setProperty ("effect", dsp::toString (p.type));
        root->setProperty ("name", p.name.trim());
        if (p.description.isNotEmpty())
            root->setProperty ("description", p.description);
        auto* params = new juce::DynamicObject();
        for (const auto& spec : dsp::paramSpecs (p.type))
            if (const auto it = p.params.find (spec.id); it != p.params.end() && std::isfinite (it->second))
                params->setProperty (spec.id, std::round (static_cast<double> (it->second) * 10000.0) / 10000.0);
        root->setProperty ("params", juce::var (params));
        return juce::JSON::toString (juce::var (root));
    }

    std::optional<UserPreset> fromJson (const juce::String& text)
    {
        juce::var root;
        if (juce::JSON::parse (text, root).failed() || ! root.isObject() || root["format"].toString() != "mseffect")
            return std::nullopt;
        const auto type = dsp::effectTypeFromString (root["effect"].toString().toStdString());
        if (! type)
            return std::nullopt;
        UserPreset p;
        p.type = *type;
        p.name = root["name"].toString().trim();
        p.description = root["description"].toString();
        if (p.name.isEmpty())
            return std::nullopt;
        if (const auto* params = root["params"].getDynamicObject())
            for (const auto& spec : dsp::paramSpecs (p.type))
                if (params->hasProperty (spec.id))
                {
                    const auto v = static_cast<float> (static_cast<double> (params->getProperty (spec.id)));
                    if (std::isfinite (v))
                        p.params[spec.id] = std::clamp (v, spec.min, spec.max);
                }
        return p;
    }

    std::vector<UserPreset> list (const juce::File& folder)
    {
        std::vector<UserPreset> out;
        for (const auto& f : folder.findChildFiles (juce::File::findFiles, false, juce::String ("*") + extension))
            if (auto p = fromJson (f.loadFileAsString()))
            {
                p->file = f;
                out.push_back (std::move (*p));
            }
        std::sort (out.begin(), out.end(), [] (const UserPreset& a, const UserPreset& b) { return a.name.compareNatural (b.name) < 0; });
        return out;
    }

    std::vector<UserPreset> listFor (const juce::File& libraryFolder, dsp::EffectType type)
    {
        auto out = list (folderFor (libraryFolder, type));
        const auto legacy = legacyFolderFor (libraryFolder, type);
        if (legacy != juce::File() && legacy.isDirectory())
        {
            for (auto& u : list (legacy))
            {
                const bool exists = std::any_of (out.begin(), out.end(),
                    [&] (const UserPreset& cur) { return cur.name.equalsIgnoreCase (u.name); });
                if (! exists)
                    out.push_back (std::move (u));
            }
            std::sort (out.begin(), out.end(), [] (const UserPreset& a, const UserPreset& b) { return a.name.compareNatural (b.name) < 0; });
        }
        return out;
    }

    juce::File fileFor (const juce::File& folder, const juce::String& name)
    {
        return folder.getChildFile (juce::File::createLegalFileName (name.trim()) + extension);
    }

    juce::Result save (const juce::File& folder, const UserPreset& p)
    {
        if (p.name.trim().isEmpty())
            return juce::Result::fail ("Give the preset a name");
        if (! folder.createDirectory())
            return juce::Result::fail ("Cannot make the folder " + folder.getFullPathName());
        const auto file = fileFor (folder, p.name);
        if (! file.replaceWithText (toJson (p)))
            return juce::Result::fail ("Cannot write " + file.getFullPathName());
        return juce::Result::ok();
    }

    std::vector<float> valuesFor (const UserPreset& p)
    {
        std::vector<float> v;
        for (const auto& spec : dsp::paramSpecs (p.type))
        {
            const auto it = p.params.find (spec.id);
            v.push_back (it != p.params.end() ? std::clamp (it->second, spec.min, spec.max) : spec.defaultValue);
        }
        return v;
    }
}
