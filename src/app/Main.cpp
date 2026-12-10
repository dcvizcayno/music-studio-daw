#include "MainComponent.h"
#include "AppLog.h"
#include "QaSession.h"
#include "ui/LookAndFeel.h"

#include <ms/engine/PluginCatalog.h>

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
        static juce::String buildDescription()              { return ms::app::applog::describeBuild (MS_VERSION_STRING, ms::app::buildId()); }

        void initialise (const juce::String& commandLine) override
        {
            // --probe-plugin <file> --probe-out <file>: the plugin scanner's child process (ADR-0050).
            // Loads one plugin, writes what it is, and quits: no window, log or audio device, so a
            // plugin that crashes only ends this process.
            {
                const auto args = juce::StringArray::fromTokens (commandLine, true);
                const auto p = args.indexOf ("--probe-plugin");
                const auto o = args.indexOf ("--probe-out");
                if (p >= 0 && p + 1 < args.size() && o >= 0 && o + 1 < args.size())
                {
                    const auto entry = ms::engine::probePluginHere (juce::File (args[p + 1].unquoted()));
                    const bool written = juce::File (args[o + 1].unquoted()).replaceWithText (ms::engine::probeAnswer (entry));
                    setApplicationReturnValue (written ? 0 : 3);
                    quit();
                    return;
                }
            }

            {
                const auto args = juce::StringArray::fromTokens (commandLine, true);
                // --version [file]: print (or write) the build description and quit. Packaging
                // checks use the file form, since a Windows GUI app has no console.
                if (const auto v = args.indexOf ("--version"); v >= 0)
                {
                    const auto text = "Music Studio " + buildDescription() + "\n";
                    if (v + 1 < args.size() && ! args[v + 1].startsWith ("-"))
                        juce::File::getCurrentWorkingDirectory().getChildFile (args[v + 1].unquoted()).replaceWithText (text);
                    else
                        std::fputs (text.toRawUTF8(), stdout);
                    quit();
                    return;
                }
            }

            ms::app::applog::start (buildDescription());

            // --crash-test: crash on purpose once the session is up, to check the crash notes
            // (and the Windows minidump) a tester inspects. Never used by the app itself.
            if (commandLine.contains ("--crash-test"))
                juce::Timer::callAfterDelay (1500, [] { volatile int* nowhere = nullptr; *nowhere = 1; });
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

            // --qa-session <stems> <out> [--model m] [--bpm n] [--title t] [--key k] [--date d] [--credit c]:
            // a headless QA pass on real stems (see QaSession.h), then quit.
            if (const auto q = args.indexOf ("--qa-session"); q >= 0 && q + 2 < args.size())
            {
                const auto cwd = juce::File::getCurrentWorkingDirectory();
                ms::app::QaSessionArgs qa;
                qa.stems = cwd.getChildFile (args[q + 1].unquoted());
                qa.out = cwd.getChildFile (args[q + 2].unquoted());
                auto value = [&args] (const char* flag, const juce::String& fallback)
                {
                    const auto i = args.indexOf (flag);
                    return i >= 0 && i + 1 < args.size() ? args[i + 1].unquoted() : fallback;
                };
                qa.model = value ("--model", {});
                qa.bpm = value ("--bpm", "0").getDoubleValue();
                qa.title = value ("--title", "QA song");
                qa.key = value ("--key", "C");
                qa.date = value ("--date", juce::Time::getCurrentTime().formatted ("%Y-%m-%d"));
                qa.credit = value ("--credit", "QA");
                juce::MessageManager::callAsync ([this, qa]
                {
                    if (! ms::app::runQaSession (content->getStudio(), qa))
                        std::fprintf (stderr, "QA session stopped early: see report.json\n");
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
