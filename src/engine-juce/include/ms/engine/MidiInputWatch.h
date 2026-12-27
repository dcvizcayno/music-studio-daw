#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include <functional>

namespace ms::engine
{
    /** Keeps every wanted MIDI input open (ADR-0220). Windows lets one program at a time open most
        USB keyboards, so an input can be plugged in and still refuse to open. This remembers which
        ones did, tries them again at each check(), and tells what changed. Message thread only. */
    class MidiInputWatch
    {
    public:
        struct Change
        {
            juce::StringArray busy;   ///< names that refused to open for the first time
            juce::StringArray back;   ///< names that were busy and are open now
        };

        std::function<bool (const juce::String& identifier)> isOpen;
        std::function<void (const juce::String& identifier)> open;

        /** Opens what is available, not in `off` and not open yet. */
        Change check (const juce::Array<juce::MidiDeviceInfo>& available, const juce::StringArray& off)
        {
            Change change;
            juce::Array<juce::MidiDeviceInfo> still;
            for (const auto& info : available)
            {
                if (off.contains (info.identifier))
                    continue;
                const bool was = refused.contains (info);
                if (! isOpen (info.identifier))
                    open (info.identifier);
                if (! isOpen (info.identifier))
                {
                    still.add (info);
                    if (! was)
                        change.busy.add (info.name);
                }
                else if (was)
                    change.back.add (info.name);
            }
            refused = still;   // unplugged and switched-off inputs are not waited for
            return change;
        }

        /** Inputs that are plugged in and wanted, but would not open at the last check. */
        [[nodiscard]] juce::StringArray busyNames() const
        {
            juce::StringArray names;
            for (const auto& info : refused)
                names.add (info.name);
            return names;
        }
        [[nodiscard]] bool isBusy (const juce::String& identifier) const
        {
            return std::any_of (refused.begin(), refused.end(), [&] (const auto& i) { return i.identifier == identifier; });
        }

    private:
        juce::Array<juce::MidiDeviceInfo> refused;
    };
}
