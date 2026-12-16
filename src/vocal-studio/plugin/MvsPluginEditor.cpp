#include "MvsPluginEditor.h"

namespace ms::mvs
{
    MvsPluginEditor::MvsPluginEditor (MvsPluginProcessor& processor)
        : AudioProcessorEditor (&processor),
          proc (processor),
          editor (processor)
    {
        addAndMakeVisible (editor);

        const int minW = static_cast<int> (ui::MvsEditorComponent::baseWidth  * ui::MvsEditorComponent::minScale);
        const int minH = static_cast<int> (ui::MvsEditorComponent::baseHeight * ui::MvsEditorComponent::minScale);
        const int maxW = static_cast<int> (ui::MvsEditorComponent::baseWidth  * ui::MvsEditorComponent::maxScale);
        const int maxH = static_cast<int> (ui::MvsEditorComponent::baseHeight * ui::MvsEditorComponent::maxScale);

        setResizable (true, false);
        setResizeLimits (minW, minH, maxW, maxH);
        if (auto* c = getConstrainer())
            c->setFixedAspectRatio (static_cast<double> (ui::MvsEditorComponent::baseWidth)
                                    / static_cast<double> (ui::MvsEditorComponent::baseHeight));

        editor.onRequestResize = [this] (int newW, int newH)
        {
            setSize (newW, newH);
        };

        setSize (ui::MvsEditorComponent::baseWidth, ui::MvsEditorComponent::baseHeight);
    }

    void MvsPluginEditor::resized()
    {
        editor.setBounds (getLocalBounds());
    }
}
