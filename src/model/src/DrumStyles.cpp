#include "ms/model/DrumStyles.h"

namespace ms::model::drums
{
    const std::vector<Style>& stylesFor (InstrumentKind kind)
    {
        static const std::vector<Style> kicks {
            { "standard", "Standard", "The original kick: punchy, medium length." },
            { "808", "808 sub", "Long, deep boom with little click. Tuned to G1; good under trap and pop." },
            { "909", "909 electronic", "Bright pitch drop and a firm click; dance and electronic." },
            { "tight", "Tight", "Very short and dry, sits out of the bass's way." },
            { "vintage", "Vintage", "Round and soft, little top end, like an old drum machine." },
            { "clicky", "Clicky", "Strong beater click that cuts through a dense mix." } };
        static const std::vector<Style> snares {
            { "standard", "Standard", "The original snare: tone plus bright noise." },
            { "tight", "Tight", "Short, high and crisp." },
            { "fat", "Fat", "Low, long and wide." },
            { "rim", "Rim", "A short knock with a high ring, like a rimshot." },
            { "brush", "Brush", "Soft swish with no tone; ballads and jazz." },
            { "clap", "Clap layer", "The standard snare with a clap on top." } };
        static const std::vector<Style> hats {
            { "standard", "Standard", "The original closed hat." },
            { "pedal", "Pedal", "The hi-hat closed with the foot: short and soft." },
            { "shaker", "Shaker", "A soft swish with a slow start." } };
        static const std::vector<Style> openHats {
            { "standard", "Standard", "The original open hat." },
            { "ride", "Ride", "A long, darker ride with a bell tone." },
            { "crash", "Crash", "A bright, long crash." } };
        static const std::vector<Style> toms {
            { "standard", "Mid tom", "The original tom." },
            { "high", "High tom", "A higher, shorter tom." },
            { "low", "Low tom", "A deep floor tom." },
            { "conga", "Conga", "A short, slapped hand drum." },
            { "cowbell", "Cowbell", "Two bright tones, like a cowbell." },
            { "clave", "Clave", "A short wooden click." } };
        static const std::vector<Style> none;
        switch (kind)
        {
            case InstrumentKind::kick:    return kicks;
            case InstrumentKind::snare:   return snares;
            case InstrumentKind::hat:     return hats;
            case InstrumentKind::openHat: return openHats;
            case InstrumentKind::tom:     return toms;
            default:                      return none;
        }
    }

    const Style* findStyle (InstrumentKind kind, const std::string& id)
    {
        for (const auto& s : stylesFor (kind))
            if (id == s.id)
                return &s;
        return nullptr;
    }

    KickVoice kickVoice (const std::string& id)
    {
        KickVoice v;   // standard
        if (id == "808")
        {
            v.baseHz = 49.0f; v.sweepHz = 55.0f; v.sweepRate = 16.0f; v.decay = 1.7f;
            v.click = 0.05f; v.drive = 1.25f; v.length = 2.2f;
        }
        else if (id == "909")
        {
            v.baseHz = 54.0f; v.sweepHz = 190.0f; v.sweepRate = 45.0f; v.decay = 8.0f;
            v.click = 0.5f; v.clickRate = 600.0f; v.drive = 2.2f; v.length = 0.7f;
        }
        else if (id == "tight")
        {
            v.baseHz = 62.0f; v.sweepHz = 140.0f; v.sweepRate = 60.0f; v.decay = 17.0f;
            v.click = 0.35f; v.drive = 1.8f; v.length = 0.35f;
        }
        else if (id == "vintage")
        {
            v.baseHz = 58.0f; v.sweepHz = 70.0f; v.sweepRate = 24.0f; v.decay = 8.5f;
            v.click = 0.08f; v.clickRate = 250.0f; v.drive = 1.3f; v.level = 0.85f; v.length = 0.6f;
        }
        else if (id == "clicky")
        {
            v.baseHz = 55.0f; v.sweepHz = 200.0f; v.sweepRate = 50.0f; v.decay = 10.0f;
            v.click = 0.9f; v.clickRate = 900.0f; v.drive = 1.9f; v.length = 0.5f;
        }
        return v;
    }

    HatVoice hatVoice (InstrumentKind kind, const std::string& id)
    {
        HatVoice v;   // the closed hat
        if (kind == InstrumentKind::openHat)
        {
            v.rate = 6.0f;
            v.length = 1.0f;
        }
        if (id == "pedal")
        {
            v.filterAHz = 6000.0f; v.rate = 70.0f; v.level = 0.4f; v.length = 0.12f;
        }
        else if (id == "shaker")
        {
            v.filterAHz = 5000.0f; v.filterBHz = 8000.0f; v.rate = 22.0f; v.level = 0.45f; v.attack = 0.012f; v.length = 0.25f;
        }
        else if (id == "ride")
        {
            v.filterAHz = 5200.0f; v.filterBHz = 8500.0f; v.rate = 2.6f; v.level = 0.32f;
            v.bellHz = 2400.0f; v.bell = 0.12f; v.length = 2.2f;
        }
        else if (id == "crash")
        {
            v.filterAHz = 4500.0f; v.filterBHz = 9000.0f; v.rate = 1.8f; v.level = 0.6f; v.length = 3.0f;
        }
        return v;
    }

    TomVoice tomVoice (const std::string& id)
    {
        TomVoice v;   // the original tom
        if (id == "high")
        {
            v.baseHz = 140.0f; v.sweepHz = 70.0f; v.decay = 11.0f; v.length = 0.55f;
        }
        else if (id == "low")
        {
            v.baseHz = 72.0f; v.sweepHz = 40.0f; v.decay = 7.0f; v.length = 0.9f;
        }
        else if (id == "conga")
        {
            v.baseHz = 220.0f; v.sweepHz = 40.0f; v.sweepRate = 40.0f; v.decay = 14.0f; v.level = 0.6f; v.slap = 0.25f; v.length = 0.4f;
        }
        else if (id == "cowbell")
        {
            v.baseHz = 545.0f; v.secondHz = 815.0f; v.sweepHz = 0.0f; v.decay = 9.0f; v.level = 0.22f; v.length = 0.5f;
        }
        else if (id == "clave")
        {
            v.baseHz = 2500.0f; v.sweepHz = 0.0f; v.decay = 45.0f; v.level = 0.6f; v.length = 0.12f;
        }
        return v;
    }

    SnareVoice snareVoice (const std::string& id)
    {
        SnareVoice v;   // standard
        if (id == "tight")
        {
            v.toneHz = 230.0f; v.toneDecay = 32.0f; v.noiseHz = 2600.0f; v.noiseDecay = 24.0f; v.length = 0.3f;
        }
        else if (id == "fat")
        {
            v.toneHz = 165.0f; v.toneDecay = 13.0f; v.toneLevel = 0.6f; v.noiseHz = 1300.0f; v.noiseQ = 0.6f;
            v.noiseDecay = 7.5f; v.length = 0.85f;
        }
        else if (id == "rim")
        {
            v.toneHz = 420.0f; v.toneDecay = 40.0f; v.toneLevel = 0.7f; v.noiseHz = 3200.0f; v.noiseQ = 1.4f;
            v.noiseDecay = 38.0f; v.highMix = 0.25f; v.bandMix = 0.6f; v.noiseLevel = 0.5f; v.length = 0.25f;
        }
        else if (id == "brush")
        {
            v.toneLevel = 0.0f; v.noiseHz = 4200.0f; v.noiseQ = 0.5f; v.noiseDecay = 6.0f; v.highMix = 0.7f;
            v.bandMix = 0.2f; v.noiseLevel = 0.55f; v.noiseAttack = 0.018f; v.length = 0.6f;
        }
        else if (id == "clap")
        {
            v.clapLayer = 0.8f; v.length = 0.5f;
        }
        return v;
    }
}
