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
        static const std::vector<Style> none;
        return kind == InstrumentKind::kick ? kicks : kind == InstrumentKind::snare ? snares : none;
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
