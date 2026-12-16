#pragma once

#include "MvsEditorComponent.h"
#include "MvsPluginProcessor.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace ms::mvs
{
    class MvsPluginEditor : public juce::AudioProcessorEditor
    {
    public:
        explicit MvsPluginEditor (MvsPluginProcessor& processor);
        ~MvsPluginEditor() override = default;

        void resized() override;

    private:
        MvsPluginProcessor& proc;
        ui::MvsEditorComponent editor;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MvsPluginEditor)
    };
}
