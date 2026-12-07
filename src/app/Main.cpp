#include "MainComponent.h"
#include "AppLog.h"
#include "ui/LookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace
{
    class MainWindow final : public juce::DocumentWindow
    {
    public:
        MainWindow (const juce::String& name, ms::app::MainComponent* content)
            : DocumentWindow (name, ms::ui::colour::canvas, DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (content, true);
            setResizable (true, false);
            setResizeLimits (1100, 700, 10000, 10000);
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
        bool moreThanOneInstanceAllowed() override          { return true; }

        void initialise (const juce::String& commandLine) override
        {
            ms::app::applog::start (getApplicationVersion());
            juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
            content = new ms::app::MainComponent();
            mainWindow = std::make_unique<MainWindow> ("Untitled song  -  Music Studio", content);

            // --screenshots <folder>: save one PNG per view and quit (docs, reviews, CI).
            const auto args = juce::StringArray::fromTokens (commandLine, true);

            // --render <file.wav>: export the demo song offline and quit.
            if (const auto r = args.indexOf ("--render"); r >= 0 && r + 1 < args.size())
            {
                const juce::File target (juce::File::getCurrentWorkingDirectory().getChildFile (args[r + 1].unquoted()));
                juce::MessageManager::callAsync ([this, target]
                {
                    const auto result = content->getStudio().exportWav (target);
                    if (result.failed())
                        std::fprintf (stderr, "Render failed: %s\n", result.message().c_str());
                    quit();
                });
                return;
            }

            if (const auto i = args.indexOf ("--screenshots"); i >= 0 && i + 1 < args.size())
            {
                const juce::File folder (juce::File::getCurrentWorkingDirectory().getChildFile (args[i + 1].unquoted()));
                juce::MessageManager::callAsync ([this, folder]
                {
                    content->saveScreenshots (folder);
                    quit();
                });
                return;
            }

            content->startSession();

            // A song given on the command line (or by the system when a .mssong file is opened).
            for (const auto& a : args)
            {
                const juce::File song (juce::File::getCurrentWorkingDirectory().getChildFile (a.unquoted()));
                if (! a.startsWith ("-") && song.hasFileExtension ("mssong") && song.existsAsFile())
                {
                    juce::MessageManager::callAsync ([this, song] { content->openSongFile (song); });
                    break;
                }
            }
        }

        void shutdown() override
        {
            mainWindow.reset();
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
            ms::app::applog::stop();
        }

        void systemRequestedQuit() override
        {
            if (content == nullptr)
            {
                quit();
                return;
            }
            content->confirmDiscard ([] (bool ok) { if (ok) juce::JUCEApplication::getInstance()->quit(); });
        }

    private:
        ms::ui::StudioLookAndFeel lookAndFeel;
        ms::app::MainComponent* content = nullptr;  // owned by the window
        std::unique_ptr<MainWindow> mainWindow;
    };
}

START_JUCE_APPLICATION (MusicStudioApplication)
