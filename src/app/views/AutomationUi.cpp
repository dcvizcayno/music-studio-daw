#include "AutomationUi.h"

#include <ms/dsp/Effects.h>

#include <algorithm>
#include <cmath>

namespace ms::app::automation
{
    namespace
    {
        constexpr float floorDb = -60.0f;
        constexpr float maxGain = 1.25f;   // the fader's top
        const float maxDb = 20.0f * std::log10 (maxGain);

        const dsp::ParamSpec* specFor (const model::Project& p, const model::AutomationLane& l, const model::Effect** effectOut = nullptr)
        {
            if (l.target != model::AutomationTarget::effectParam)
                return nullptr;
            const auto* e = const_cast<model::Project&> (p).findEffect (l.effectId);
            if (effectOut != nullptr)
                *effectOut = e;
            if (e == nullptr)
                return nullptr;
            const auto type = dsp::effectTypeFromString (e->type);
            if (! type)
                return nullptr;
            const auto index = dsp::paramIndex (*type, l.param);
            return index >= 0 ? &dsp::paramSpecs (*type)[static_cast<size_t> (index)] : nullptr;
        }

        juce::String channelName (const model::Project& p, int channel)
        {
            if (channel == 0)
                return "Master";
            if (channel > 0 && channel < static_cast<int> (p.mixer.size()))
            {
                const auto n = juce::String::fromUTF8 (p.mixer[static_cast<size_t> (channel)].name.c_str());
                return n.isNotEmpty() ? n : "Ch " + juce::String (channel);
            }
            return "Ch " + juce::String (channel);
        }
    }

    float toNorm (const model::Project& p, const model::AutomationLane& l, float v)
    {
        switch (l.target)
        {
            case model::AutomationTarget::volume:
            {
                if (v <= 0.0f)
                    return 0.0f;
                const auto db = std::clamp (20.0f * std::log10 (v), floorDb, maxDb);
                return (db - floorDb) / (maxDb - floorDb);
            }
            case model::AutomationTarget::pan:
                return std::clamp ((v + 1.0f) * 0.5f, 0.0f, 1.0f);
            case model::AutomationTarget::effectParam:
            {
                const auto* s = specFor (p, l);
                if (s == nullptr || s->max <= s->min)
                    return 0.5f;
                v = std::clamp (v, s->min, s->max);
                if (s->logarithmic && s->min > 0.0f)
                    return std::log (v / s->min) / std::log (s->max / s->min);
                return (v - s->min) / (s->max - s->min);
            }
        }
        return 0.0f;
    }

    float fromNorm (const model::Project& p, const model::AutomationLane& l, float n)
    {
        n = std::clamp (n, 0.0f, 1.0f);
        switch (l.target)
        {
            case model::AutomationTarget::volume:
            {
                if (n <= 0.001f)
                    return 0.0f;
                const auto db = floorDb + n * (maxDb - floorDb);
                return std::min (maxGain, std::pow (10.0f, db / 20.0f));
            }
            case model::AutomationTarget::pan:
                return n * 2.0f - 1.0f;
            case model::AutomationTarget::effectParam:
            {
                const auto* s = specFor (p, l);
                if (s == nullptr)
                    return 0.0f;
                if (s->toggle)
                    return n >= 0.5f ? 1.0f : 0.0f;
                if (s->logarithmic && s->min > 0.0f)
                    return s->min * std::pow (s->max / s->min, n);
                return s->min + n * (s->max - s->min);
            }
        }
        return 0.0f;
    }

    float currentControlValue (const model::Project& p, const model::AutomationLane& l)
    {
        if (l.channel < 0 || l.channel >= static_cast<int> (p.mixer.size()))
            return 0.0f;
        const auto& mc = p.mixer[static_cast<size_t> (l.channel)];
        switch (l.target)
        {
            case model::AutomationTarget::volume: return mc.volume;
            case model::AutomationTarget::pan:    return mc.pan;
            case model::AutomationTarget::effectParam:
            {
                const model::Effect* e = nullptr;
                const auto* s = specFor (p, l, &e);
                if (s == nullptr || e == nullptr)
                    return 0.0f;
                const auto it = e->params.find (l.param);
                return it != e->params.end() ? it->second : s->defaultValue;
            }
        }
        return 0.0f;
    }

    juce::String valueText (const model::Project& p, const model::AutomationLane& l, float v)
    {
        switch (l.target)
        {
            case model::AutomationTarget::volume:
                return v <= 0.001f ? juce::String ("-inf dB") : juce::String (20.0f * std::log10 (v), 1) + " dB";
            case model::AutomationTarget::pan:
            {
                const auto pct = juce::roundToInt (std::abs (v) * 100.0f);
                return pct == 0 ? juce::String ("C") : juce::String (pct) + (v < 0.0f ? " L" : " R");
            }
            case model::AutomationTarget::effectParam:
            {
                const auto* s = specFor (p, l);
                if (s == nullptr)
                    return juce::String (v, 2);
                if (s->toggle)
                    return v >= 0.5f ? "On" : "Off";
                const juce::String unit (s->unit);
                const auto decimals = std::abs (v) >= 100.0f ? 0 : std::abs (v) >= 10.0f ? 1 : 2;
                return juce::String (v, decimals) + (unit.isEmpty() ? juce::String() : " " + unit);
            }
        }
        return {};
    }

    juce::String name (const model::Project& p, const model::AutomationLane& l)
    {
        const auto ch = channelName (p, l.channel);
        switch (l.target)
        {
            case model::AutomationTarget::volume: return ch + "  Volume";
            case model::AutomationTarget::pan:    return ch + "  Pan";
            case model::AutomationTarget::effectParam:
            {
                const model::Effect* e = nullptr;
                const auto* s = specFor (p, l, &e);
                if (e == nullptr)
                    return ch + "  (effect removed)";
                const auto type = dsp::effectTypeFromString (e->type);
                const juce::String fx = type ? juce::String (dsp::displayName (*type)) : juce::String ("Plugin");
                return ch + "  " + fx + " " + (s != nullptr ? juce::String (s->name).toLowerCase() : juce::String (l.param));
            }
        }
        return ch;
    }

    bool isPlayable (const model::Project& p, const model::AutomationLane& l)
    {
        if (l.channel < 0 || l.channel >= static_cast<int> (p.mixer.size()))
            return false;
        return l.target != model::AutomationTarget::effectParam || specFor (p, l) != nullptr;
    }

    juce::PopupMenu targetsMenu (const model::Project& p, AddLane add)
    {
        juce::PopupMenu menu;
        auto has = [&p] (model::AutomationTarget t, int ch, model::Id fx = model::invalidId, const std::string& param = {})
        {
            return p.findLaneFor (t, ch, fx, param) != nullptr;
        };

        for (int ch = 0; ch < static_cast<int> (p.mixer.size()); ++ch)
        {
            juce::PopupMenu sub;
            sub.addItem ("Volume", true, has (model::AutomationTarget::volume, ch),
                         [add, ch] { add (model::AutomationTarget::volume, ch, model::invalidId, {}); });
            if (ch > 0)
                sub.addItem ("Pan", true, has (model::AutomationTarget::pan, ch),
                             [add, ch] { add (model::AutomationTarget::pan, ch, model::invalidId, {}); });

            for (const auto& e : p.mixer[static_cast<size_t> (ch)].effects)
            {
                const auto type = dsp::effectTypeFromString (e.type);
                if (! type)
                    continue;   // plugin parameters come with plugin state (part E)
                juce::PopupMenu params;
                for (const auto& spec : dsp::paramSpecs (*type))
                {
                    const std::string id = spec.id;
                    params.addItem (spec.name, true, has (model::AutomationTarget::effectParam, ch, e.id, id),
                                    [add, ch, fxId = e.id, id] { add (model::AutomationTarget::effectParam, ch, fxId, id); });
                }
                sub.addSeparator();
                sub.addSubMenu (dsp::displayName (*type), params);
            }
            menu.addSubMenu (channelName (p, ch), sub);
        }
        return menu;
    }
}
