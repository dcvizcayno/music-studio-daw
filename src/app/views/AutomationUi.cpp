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

        const model::Effect* pluginEffect (const model::Project& p, const model::AutomationLane& l)
        {
            if (! isPluginLane (l))
                return nullptr;
            const auto* e = const_cast<model::Project&> (p).findEffect (l.effectId);
            return e != nullptr && e->isPlugin() ? e : nullptr;
        }

        juce::String pluginName (const model::Effect& e)
        {
            return juce::File (juce::String::fromUTF8 (e.pluginPath.c_str())).getFileNameWithoutExtension();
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

    bool isPluginLane (const model::AutomationLane& l)
    {
        return l.target == model::AutomationTarget::effectParam && l.param.rfind ("plugin:", 0) == 0;
    }

    float toNorm (const model::Project& p, const model::AutomationLane& l, float v)
    {
        if (isPluginLane (l))
            return std::clamp (v, 0.0f, 1.0f);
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
            case model::AutomationTarget::sendLevel:
            {
                if (v <= 0.0f)
                    return 0.0f;
                const auto db = std::clamp (20.0f * std::log10 (v), floorDb, model::Send::maxLevelDb);
                return (db - floorDb) / (model::Send::maxLevelDb - floorDb);
            }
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
        if (isPluginLane (l))
            return n;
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
            case model::AutomationTarget::sendLevel:
            {
                if (n <= 0.001f)
                    return 0.0f;
                const auto db = floorDb + n * (model::Send::maxLevelDb - floorDb);
                return std::min (model::Send::maxLevel, std::pow (10.0f, db / 20.0f));
            }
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
        if (const auto* e = pluginEffect (p, l))
        {
            const auto it = e->params.find (l.param);   // the value when the lane was made
            return it != e->params.end() ? std::clamp (it->second, 0.0f, 1.0f) : 0.5f;
        }
        switch (l.target)
        {
            case model::AutomationTarget::volume: return mc.volume;
            case model::AutomationTarget::pan:    return mc.pan;
            case model::AutomationTarget::sendLevel:
            {
                for (const auto& sd : mc.sends)
                    if (sd.target == l.sendTarget)
                        return sd.level;
                return 0.0f;
            }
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
        if (isPluginLane (l))
            return juce::String (juce::roundToInt (std::clamp (v, 0.0f, 1.0f) * 100.0f)) + "%";
        switch (l.target)
        {
            case model::AutomationTarget::volume:
            case model::AutomationTarget::sendLevel:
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
        if (isPluginLane (l))
        {
            const auto* e = pluginEffect (p, l);
            if (e == nullptr)
                return ch + "  (plugin removed)";
            const auto param = l.label.empty() ? juce::String::fromUTF8 (l.param.c_str()) : juce::String::fromUTF8 (l.label.c_str());
            return ch + "  " + pluginName (*e) + " " + param;
        }
        switch (l.target)
        {
            case model::AutomationTarget::volume: return ch + "  Volume";
            case model::AutomationTarget::pan:    return ch + "  Pan";
            case model::AutomationTarget::sendLevel:
            {
                if (! isPlayable (p, l))
                    return ch + "  (send removed)";
                return ch + juce::String::fromUTF8 ("  Send \xe2\x86\x92 ") + channelName (p, l.sendTarget);
            }
            case model::AutomationTarget::effectParam:
            {
                const model::Effect* e = nullptr;
                const auto* s = specFor (p, l, &e);
                if (e == nullptr)
                    return ch + "  (effect removed)";
                const auto type = dsp::effectTypeFromString (e->type);
                const auto* retired = model::retiredNativeEffectDisplayName (e->type);
                const juce::String fx = type ? juce::String (dsp::displayName (*type))
                                      : retired != nullptr ? juce::String (retired)
                                                           : juce::String ("Plugin");
                return ch + "  " + fx + " " + (s != nullptr ? juce::String (s->name).toLowerCase() : juce::String (l.param));
            }
        }
        return ch;
    }

    bool isPlayable (const model::Project& p, const model::AutomationLane& l)
    {
        if (l.channel < 0 || l.channel >= static_cast<int> (p.mixer.size()))
            return false;
        if (isPluginLane (l))
            return pluginEffect (p, l) != nullptr;
        if (l.target == model::AutomationTarget::sendLevel)
        {
            if (l.channel <= 0 || l.sendTarget <= 0 || l.sendTarget >= static_cast<int> (p.mixer.size()))
                return false;
            const auto& sends = p.mixer[static_cast<size_t> (l.channel)].sends;
            return std::any_of (sends.begin(), sends.end(), [&l] (const model::Send& s) { return s.target == l.sendTarget; });
        }
        return l.target != model::AutomationTarget::effectParam || specFor (p, l) != nullptr;
    }

    void addShapeItems (juce::PopupMenu& m, model::AutomationShape current, int firstId, bool enabled)
    {
        static constexpr const char* names[model::numAutomationShapes] {
            "Curve", "S-curve", "Smooth", "Half sine", "Hold", "Stairs", "Smooth stairs", "Pulse", "Wave" };
        for (int i = 0; i < model::numAutomationShapes; ++i)
            m.addItem (firstId + i, names[i], enabled, enabled && static_cast<int> (current) == i);
    }

    std::optional<float> parseValue (const model::Project& p, const model::AutomationLane& l, const juce::String& typed)
    {
        const auto t = typed.trim().toLowerCase().replaceCharacter (',', '.');
        const bool decibels = l.target == model::AutomationTarget::volume || l.target == model::AutomationTarget::sendLevel;
        if (decibels && t.startsWith ("-inf"))
            return 0.0f;
        if (l.target == model::AutomationTarget::pan && (t == "c" || t == "centre" || t == "center"))
            return 0.0f;
        const auto* s = specFor (p, l);
        if (s != nullptr && s->toggle && (t == "on" || t == "off"))
            return t == "on" ? 1.0f : 0.0f;
        if (! t.containsAnyOf ("0123456789"))
            return std::nullopt;
        auto v = t.getFloatValue();
        if (! std::isfinite (v))
            return std::nullopt;
        if (decibels)
            v = v <= floorDb ? 0.0f : std::pow (10.0f, v / 20.0f);
        else if (l.target == model::AutomationTarget::pan)
            v = (t.endsWithChar ('l') ? -std::abs (v) : v) / 100.0f;
        else if (isPluginLane (l))
            v /= 100.0f;
        else if (t.endsWith ("khz") || t.endsWithChar ('k'))
            v *= 1000.0f;
        const auto lo = fromNorm (p, l, 0.0f), hi = fromNorm (p, l, 1.0f);
        return std::clamp (v, std::min (lo, hi), std::max (lo, hi));
    }

    std::optional<juce::Point<float>> tensionHandle (const model::Project& p, const model::AutomationLane& l, size_t i,
                                                     juce::Point<float> from, juce::Point<float> to, juce::Rectangle<float> area)
    {
        if (i + 1 >= l.points.size() || to.x - from.x < 30.0f || std::abs (to.y - from.y) < 1.0f
            || l.points[i].shape == model::AutomationShape::hold)
            return std::nullopt;
        const auto& a = l.points[i];
        const auto& b = l.points[i + 1];
        const auto x = (from.x + to.x) * 0.5f;
        if (model::automationRepeats (a.shape, a.curve) > 0)
            return juce::Point<float> { x, (from.y + to.y) * 0.5f };   // steady: the value there jumps about
        const auto v = a.value + (b.value - a.value) * model::shapeCurve (0.5f, a.curve, a.shape);
        if (a.shape == model::AutomationShape::sCurve || (a.shape == model::AutomationShape::curve && std::abs (a.curve) < 1.0e-4f))
            return juce::Point<float> { x, (from.y + to.y) * 0.5f };
        return juce::Point<float> { x, area.getBottom() - toNorm (p, l, v) * area.getHeight() };
    }

    float draggedTension (const model::AutomationPoint& a, const model::AutomationPoint& b, float start, float up)
    {
        // Up means more steps or waves; otherwise it bows the segment up, whichever way it runs.
        const bool more = model::automationRepeats (a.shape, a.curve) > 0;
        return std::clamp (start + (more || b.value < a.value ? up : -up) * 2.0f, -1.0f, 1.0f);
    }

    juce::PopupMenu targetsMenu (const model::Project& p, AddLane add, PluginParams pluginParams)
    {
        juce::PopupMenu menu;
        auto has = [&p] (model::AutomationTarget t, int ch, model::Id fx = model::invalidId, const std::string& param = {}, int sendTarget = -1)
        {
            return p.findLaneFor (t, ch, fx, param, sendTarget) != nullptr;
        };

        for (int ch = 0; ch < static_cast<int> (p.mixer.size()); ++ch)
        {
            juce::PopupMenu sub;
            sub.addItem ("Volume", true, has (model::AutomationTarget::volume, ch),
                         [add, ch] { add (model::AutomationTarget::volume, ch, model::invalidId, {}, {}, -1); });
            if (ch > 0)
                sub.addItem ("Pan", true, has (model::AutomationTarget::pan, ch),
                             [add, ch] { add (model::AutomationTarget::pan, ch, model::invalidId, {}, {}, -1); });

            if (const auto& sends = p.mixer[static_cast<size_t> (ch)].sends; ch > 0 && ! sends.empty())
            {
                juce::PopupMenu sendSub;
                for (const auto& sd : sends)
                {
                    const auto tgt = sd.target;
                    sendSub.addItem (juce::String::fromUTF8 ("Send \xe2\x86\x92 ") + channelName (p, tgt), true,
                                     has (model::AutomationTarget::sendLevel, ch, model::invalidId, {}, tgt),
                                     [add, ch, tgt] { add (model::AutomationTarget::sendLevel, ch, model::invalidId, {}, {}, tgt); });
                }
                sub.addSeparator();
                sub.addSubMenu ("Sends", sendSub);
            }

            for (const auto& e : p.mixer[static_cast<size_t> (ch)].effects)
            {
                if (e.isPlugin())
                {
                    const auto list = pluginParams ? pluginParams (e.id) : std::vector<std::pair<std::string, std::string>> {};
                    const auto title = pluginName (e);
                    sub.addSeparator();
                    if (list.empty())
                    {
                        sub.addItem (title + " (no automatable parameters, or not loaded)", false, false, [] {});
                        continue;
                    }
                    // Long lists are split into pages of 32 so the menu stays on screen.
                    constexpr size_t page = 32;
                    juce::PopupMenu params;
                    for (size_t start = 0; start < list.size() && start < 2048; start += page)
                    {
                        juce::PopupMenu chunk;
                        for (size_t i = start; i < std::min (list.size(), start + page); ++i)
                        {
                            const auto id = "plugin:" + list[i].first;
                            const auto label = list[i].second;
                            chunk.addItem (juce::String::fromUTF8 (label.c_str()), true, has (model::AutomationTarget::effectParam, ch, e.id, id),
                                           [add, ch, fxId = e.id, id, label] { add (model::AutomationTarget::effectParam, ch, fxId, id, label, -1); });
                        }
                        if (list.size() <= page)
                            params = chunk;
                        else
                            params.addSubMenu (juce::String (static_cast<int> (start + 1)) + " to " + juce::String (static_cast<int> (std::min (list.size(), start + page))), chunk);
                    }
                    sub.addSubMenu (title, params);
                    continue;
                }
                const auto type = dsp::effectTypeFromString (e.type);
                if (! type)
                    continue;
                juce::PopupMenu params;
                for (const auto& spec : dsp::paramSpecs (*type))
                {
                    const std::string id = spec.id;
                    params.addItem (spec.name, true, has (model::AutomationTarget::effectParam, ch, e.id, id),
                                    [add, ch, fxId = e.id, id] { add (model::AutomationTarget::effectParam, ch, fxId, id, {}, -1); });
                }
                sub.addSeparator();
                sub.addSubMenu (dsp::displayName (*type), params);
            }
            menu.addSubMenu (channelName (p, ch), sub);
        }
        return menu;
    }
}
