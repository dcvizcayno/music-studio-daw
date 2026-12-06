#include "MainComponent.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace
{
    class MainWindow final : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (const juce::String& name)
            : DocumentWindow (name,
                              ms::ui::tokens::colour::background,
                              DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new ms::app::MainComponent(), true);
            setResizable (true, true);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override
        {
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
        }

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

    class MusicStudioApplication final : public juce::JUCEApplication
    {
    public:
        const juce::String getApplicationName() override    { return "Music Studio"; }
        const juce::String getApplicationVersion() override { return MS_VERSION_STRING; }
        bool moreThanOneInstanceAllowed() override          { return false; }

        void initialise (const juce::String&) override
        {
            mainWindow = std::make_unique<MainWindow> (getApplicationName() + " (Phase 0 spike)");
        }

        void shutdown() override
        {
            mainWindow.reset();
        }

        void systemRequestedQuit() override
        {
            quit();
        }

    private:
        std::unique_ptr<MainWindow> mainWindow;
    };
}

START_JUCE_APPLICATION (MusicStudioApplication)
