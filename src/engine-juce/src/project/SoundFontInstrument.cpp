#include "SoundFontInstrument.h"

#include <ms/core/Paths.h>
#include <ms/engine/SoundFonts.h>
#include <ms/model/GeneralMidi.h>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <limits>
#include <map>
#include <mutex>

#if defined(__GNUC__)
 #pragma GCC diagnostic push
 #pragma GCC diagnostic ignored "-Wconversion"
 #pragma GCC diagnostic ignored "-Wsign-conversion"
 #pragma GCC diagnostic ignored "-Wshadow"
 #pragma GCC diagnostic ignored "-Wfloat-conversion"
 #pragma GCC diagnostic ignored "-Wdouble-promotion"
 #pragma GCC diagnostic ignored "-Wcast-align"
 #pragma GCC diagnostic ignored "-Wold-style-cast"
 #pragma GCC diagnostic ignored "-Wuseless-cast"
 #pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
 #pragma GCC diagnostic ignored "-Wunused-parameter"
 #pragma GCC diagnostic ignored "-Wunused-function"
 #pragma GCC diagnostic ignored "-Wsign-compare"
 #pragma GCC diagnostic ignored "-Wpedantic"
 #if defined(__clang__)
  #pragma GCC diagnostic ignored "-Wimplicit-int-float-conversion"
  #pragma GCC diagnostic ignored "-Wcomma"
  #pragma GCC diagnostic ignored "-Wzero-as-null-pointer-constant"
  #pragma GCC diagnostic ignored "-Wextra-semi-stmt"
  #pragma GCC diagnostic ignored "-Wmissing-prototypes"
 #endif
#elif defined(_MSC_VER)
 #pragma warning(push, 0)
#endif
#define TSF_IMPLEMENTATION
#define TSF_NO_STDIO
#include "tsf.h"
#if defined(__GNUC__)
 #pragma GCC diagnostic pop
#elif defined(_MSC_VER)
 #pragma warning(pop)
#endif

namespace ms::engine
{
    namespace
    {
        struct Registry
        {
            std::mutex lock;
            std::string defaultPath;
            std::map<std::string, std::weak_ptr<SoundFontBank>> banks;
            /** Why a path did not load, and the file as it was then: a failure is only reused
                while the file is unchanged, so a restored .sf2 or a remounted drive loads
                without a restart (audit M7). */
            struct Failure
            {
                std::string error;
                bool existed = false;
                juce::int64 size = 0, modified = 0;
            };
            std::map<std::string, Failure> failures;
        };

        Registry& registry()
        {
            static Registry r;
            return r;
        }

        int presetIndexFor (tsf* f, int bank, int program, bool& exact) noexcept
        {
            exact = true;
            if (const auto i = tsf_get_presetindex (f, bank, program); i >= 0)
                return i;
            exact = false;
            if (bank == model::gm::drumBank)
            {
                if (const auto i = tsf_get_presetindex (f, bank, 0); i >= 0)   // the standard kit
                    return i;
            }
            else if (const auto i = tsf_get_presetindex (f, 0, program); i >= 0)
                return i;
            if (const auto i = tsf_get_presetindex (f, 0, 0); i >= 0)
                return i;
            return tsf_get_presetcount (f) > 0 ? 0 : -1;
        }
    }

    SoundFontBank::~SoundFontBank()
    {
        if (font != nullptr)
            tsf_close (font);
    }

    void setDefaultSoundFont (const std::string& utf8Path)
    {
        auto& r = registry();
        const std::scoped_lock guard (r.lock);
        r.defaultPath = utf8Path;
    }

    std::string defaultSoundFont()
    {
        auto& r = registry();
        const std::scoped_lock guard (r.lock);
        return r.defaultPath;
    }

    std::shared_ptr<SoundFontBank> openSoundFont (const std::string& requested, std::string& error)
    {
        auto& r = registry();
        const std::scoped_lock guard (r.lock);
        const auto path = requested.empty() ? r.defaultPath : requested;
        if (path.empty())
        {
            error = "the General MIDI sounds are not installed";
            return nullptr;
        }
        if (const auto it = r.banks.find (path); it != r.banks.end())
            if (auto bank = it->second.lock())
                return bank;
        // Read through JUCE so non-ASCII paths work everywhere, then parse from memory.
        const juce::File file (juce::String::fromUTF8 (path.c_str()));
        const auto exists = file.existsAsFile();
        const auto size = exists ? file.getSize() : 0;
        const auto modified = exists ? file.getLastModificationTime().toMilliseconds() : 0;
        if (const auto it = r.failures.find (path); it != r.failures.end())
        {
            if (it->second.existed == exists && it->second.size == size && it->second.modified == modified)
            {
                error = it->second.error;
                return nullptr;
            }
            r.failures.erase (it);   // the file changed: try again
        }

        juce::MemoryBlock data;
        tsf* loaded = nullptr;
        if (! exists)
            error = "the SoundFont " + file.getFileName().toStdString() + " is missing";
        else if (! file.loadFileAsData (data) || data.getSize() > static_cast<size_t> (std::numeric_limits<int>::max()))
            error = "cannot read " + file.getFileName().toStdString();
        else if ((loaded = tsf_load_memory (data.getData(), static_cast<int> (data.getSize()))) == nullptr)
            error = file.getFileName().toStdString() + " is not a SoundFont 2 file";

        if (loaded == nullptr)
        {
            r.failures[path] = { error, exists, size, modified };
            return nullptr;
        }
        auto bank = std::make_shared<SoundFontBank> (loaded);
        r.banks[path] = bank;
        return bank;
    }

    std::vector<SoundFontPreset> soundFontPresets (const std::string& utf8Path)
    {
        std::string error;
        const auto bank = openSoundFont (utf8Path, error);
        std::vector<SoundFontPreset> out;
        if (bank == nullptr)
            return out;
        auto* f = bank->get();
        // tsf has no getter for a preset's bank and number, so walk the GM ranges.
        for (const auto b : { 0, model::gm::drumBank })
            for (int p = 0; p < 128; ++p)
                if (const auto* name = tsf_bank_get_presetname (f, b, p))
                    out.push_back ({ b, p, name });
        return out;
    }

    bool soundFontAvailable (const std::string& utf8Path, std::string& error)
    {
        return openSoundFont (utf8Path, error) != nullptr;
    }

    // ---------------------------------------------------------------------------------
    SoundFontInstrument::SoundFontInstrument (std::shared_ptr<SoundFontBank> bank, int bankNum, int prog)
        : shared (std::move (bank)), bankNumber (bankNum), program (std::clamp (prog, 0, 127))
    {
        if (shared != nullptr)
            voice = tsf_copy (shared->get());
        scratch.resize (static_cast<size_t> (maxSpan) * 2);
    }

    SoundFontInstrument::~SoundFontInstrument()
    {
        if (voice != nullptr)
            tsf_close (voice);
    }

    void SoundFontInstrument::prepare (double sampleRate)
    {
        if (voice == nullptr)
            return;
        tsf_reset (voice);
        tsf_set_output (voice, TSF_STEREO_UNWEAVED, static_cast<int> (std::lround (sampleRate)), 0.0f);
        tsf_set_max_voices (voice, maxVoices);   // pre-allocates: note on never allocates after this
        const auto index = presetIndexFor (voice, bankNumber, program, exact);
        if (index >= 0)
            tsf_channel_set_presetindex (voice, 0, index);   // also allocates the channel
    }

    void SoundFontInstrument::allNotesOff() noexcept
    {
        if (voice != nullptr)
            tsf_channel_note_off_all (voice, 0);
    }

    void SoundFontInstrument::handle (const juce::uint8* d, int size) noexcept
    {
        if (size < 2)
            return;
        const auto status = d[0] & 0xf0;
        const int d1 = d[1] & 0x7f;
        const int d2 = size > 2 ? d[2] & 0x7f : 0;
        if (status == 0x90 && d2 > 0)
            tsf_channel_note_on (voice, 0, d1, static_cast<float> (d2) / 127.0f);
        else if (status == 0x80 || status == 0x90)
            tsf_channel_note_off (voice, 0, d1);
        else if (status == 0xb0 && d1 != 0 && d1 != 32)   // bank select would change the sound
            tsf_channel_midi_control (voice, 0, d1, d2);
        else if (status == 0xe0)
            tsf_channel_set_pitchwheel (voice, 0, (d2 << 7) | d1);
        else if (status == 0xc0 && bankNumber != model::gm::drumBank)   // follow program changes (ADR-0036); kits stay kits
        {
            bool exactMatch = false;
            if (const auto index = presetIndexFor (voice, bankNumber, d1, exactMatch); index >= 0)
                tsf_channel_set_presetindex (voice, 0, index);
        }
    }

    void SoundFontInstrument::renderSpan (float* left, float* right, int numSamples) noexcept
    {
        while (numSamples > 0)
        {
            const auto n = std::min (numSamples, maxSpan);
            // Unweaved output: n left samples, then n right samples.
            tsf_render_float (voice, scratch.data(), n, 0);
            juce::FloatVectorOperations::add (left, scratch.data(), n);
            juce::FloatVectorOperations::add (right, scratch.data() + n, n);
            left += n;
            right += n;
            numSamples -= n;
        }
    }

    void SoundFontInstrument::render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept
    {
        if (voice == nullptr)
            return;
        int done = 0;
        for (const auto meta : events)
        {
            const auto at = std::clamp (meta.samplePosition, 0, numSamples);
            if (at > done)
            {
                renderSpan (left + done, right + done, at - done);
                done = at;
            }
            handle (meta.data, meta.numBytes);
        }
        if (numSamples > done)
            renderSpan (left + done, right + done, numSamples - done);
    }
}
