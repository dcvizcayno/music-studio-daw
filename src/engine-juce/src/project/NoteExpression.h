#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

/** Per-note properties for the built-in synth and sampler (ADR-0068): pan, fine pitch, mod X
    and Y for the next note on a key, and slides and portamento as pitch glides of sounding
    voices. The player sends them to those instruments only, as short system exclusive
    messages in the instrument's own MIDI buffer, just before the note-on they belong to:

        F0 7D 4D <type> <key> <aux> <value high 7 bits> <value low 7 bits> F7

    0x7D is the MIDI manufacturer id set aside for non-commercial use; the messages never
    leave the app (plugins and SoundFonts never get them). Real-time safe, header only. */
namespace ms::engine::expression
{
    inline constexpr std::uint8_t manufacturer = 0x7d, tag = 0x4d;
    inline constexpr int messageBytes = 9;

    enum class Type : std::uint8_t
    {
        pan = 1,      ///< value 0..16383 (8192 centre) for the next note on `key`
        fine = 2,     ///< value 0..16383: one semitone down .. 8192 none .. one up
        modX = 3,     ///< value 0..16383, 8192 neutral: filter cutoff
        modY = 4,     ///< value 0..16383, 8192 neutral: filter resonance
        glide = 5,    ///< voices sounding `key` glide to aux-64 semitones from it over value milliseconds
        porta = 6     ///< the next note on `key` starts aux-64 semitones away and glides home over value ms
    };

    struct Message
    {
        Type type = Type::pan;
        int key = 0;
        int aux = 64;
        int value = 8192;

        [[nodiscard]] float unit() const noexcept { return static_cast<float> (value) / 16383.0f; }
        [[nodiscard]] int semitones() const noexcept { return aux - 64; }
        [[nodiscard]] float seconds() const noexcept { return static_cast<float> (value) / 1000.0f; }
    };

    [[nodiscard]] inline int toValue (float unit) noexcept
    {
        return static_cast<int> (std::lround (std::clamp (unit, 0.0f, 1.0f) * 16383.0f));
    }

    /** Writes one message into out (messageBytes long). */
    inline void encode (std::uint8_t* out, Type type, int key, int aux, int value) noexcept
    {
        value = std::clamp (value, 0, 16383);
        out[0] = 0xf0;
        out[1] = manufacturer;
        out[2] = tag;
        out[3] = static_cast<std::uint8_t> (type);
        out[4] = static_cast<std::uint8_t> (std::clamp (key, 0, 127));
        out[5] = static_cast<std::uint8_t> (std::clamp (aux, 0, 127));
        out[6] = static_cast<std::uint8_t> ((value >> 7) & 0x7f);
        out[7] = static_cast<std::uint8_t> (value & 0x7f);
        out[8] = 0xf7;
    }

    /** True (and fills m) when the bytes are one of these messages. */
    [[nodiscard]] inline bool decode (const std::uint8_t* d, int size, Message& m) noexcept
    {
        if (size != messageBytes || d[0] != 0xf0 || d[1] != manufacturer || d[2] != tag || d[8] != 0xf7 || d[3] < 1 || d[3] > 6)
            return false;
        m.type = static_cast<Type> (d[3]);
        m.key = d[4] & 0x7f;
        m.aux = d[5] & 0x7f;
        m.value = ((d[6] & 0x7f) << 7) | (d[7] & 0x7f);
        return true;
    }

    /** What the next note-on of each key starts with; taken (and cleared) by that note-on. */
    struct NextNote
    {
        float pan = 0.5f, fineSemitones = 0.0f, modX = 0.5f, modY = 0.5f;
        float portaFrom = 0.0f, portaSeconds = 0.0f;
    };

    class Pending
    {
    public:
        /** Stores a pan, fine, modX, modY or porta message. Returns false for a glide (the
            caller applies it to its sounding voices). */
        bool store (const Message& m) noexcept
        {
            auto& n = next[static_cast<size_t> (m.key & 0x7f)];
            switch (m.type)
            {
                case Type::pan:   n.pan = m.unit(); return true;
                case Type::fine:  n.fineSemitones = (m.unit() - 0.5f) * 2.0f; return true;
                case Type::modX:  n.modX = m.unit(); return true;
                case Type::modY:  n.modY = m.unit(); return true;
                case Type::porta: n.portaFrom = static_cast<float> (m.semitones()); n.portaSeconds = m.seconds(); return true;
                case Type::glide: return false;
            }
            return false;
        }

        [[nodiscard]] NextNote take (int key) noexcept
        {
            auto& slot = next[static_cast<size_t> (key & 0x7f)];
            const auto n = slot;
            slot = {};
            return n;
        }

        void clear() noexcept { next.fill ({}); }

    private:
        std::array<NextNote, 128> next {};
    };

    /** A voice's pitch offset in semitones that can glide to a target. */
    struct Glide
    {
        float semitones = 0.0f, target = 0.0f, step = 0.0f;
        int remaining = 0;

        void start (float from, float to, float seconds, float sampleRate) noexcept
        {
            semitones = from;
            setTarget (to, seconds, sampleRate);
        }

        void setTarget (float to, float seconds, float sampleRate) noexcept
        {
            target = to;
            remaining = std::max (1, static_cast<int> (seconds * sampleRate));
            step = (target - semitones) / static_cast<float> (remaining);
        }

        /** One sample on; true while the offset is still moving. */
        bool advance() noexcept
        {
            if (remaining <= 0)
                return false;
            semitones += step;
            if (--remaining == 0)
                semitones = target;
            return true;
        }
    };

    /** Equal-power pan gains for 0..1 (0.5 centre is 1/sqrt 2 each side scaled back to unity). */
    inline void panGains (float pan, float& left, float& right) noexcept
    {
        const auto p = std::clamp (pan, 0.0f, 1.0f);
        // Balance law: centre keeps both sides at unity, so notes without a pan sound as before.
        left = p > 0.5f ? (1.0f - p) * 2.0f : 1.0f;
        right = p < 0.5f ? p * 2.0f : 1.0f;
    }
}
