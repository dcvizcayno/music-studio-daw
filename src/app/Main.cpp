#include "MainComponent.h"
#include "AppLog.h"
#include "ui/LookAndFeel.h"
#include "views/ViewUtils.h"

#include <ms/engine/PluginCatalog.h>
#include <ms/engine/PluginSandbox.h>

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
            ms::app::setAppMainWindow (this);
        }

        ~MainWindow() override
        {
            if (ms::app::appMainWindow() == this)
                ms::app::setAppMainWindow (nullptr);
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
        const juce::String getApplicationName() override    { return "Mr Music Studio"; }
        const juce::String getApplicationVersion() override { return MS_VERSION_STRING; }
        bool moreThanOneInstanceAllowed() override          { return true; }
        static juce::String buildDescription()              { return ms::app::buildinfo::describeBuild (ms::app::applog::currentBuildInfo()); }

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

            // --plugin-host-worker <pipe> --plugin-file <path> [--role effect|instrument]:
            // out-of-process plugin hosting sandbox worker (P2-5, ADR-0179).
            {
                const auto args = juce::StringArray::fromTokens (commandLine, true);
                const auto pipeIdx = args.indexOf ("--plugin-host-worker");
                const auto fileIdx = args.indexOf ("--plugin-file");
                if (pipeIdx >= 0 && pipeIdx + 1 < args.size() && fileIdx >= 0 && fileIdx + 1 < args.size())
                {
                    auto role = ms::engine::PluginRole::instrument;
                    if (const auto roleIdx = args.indexOf ("--role"); roleIdx >= 0 && roleIdx + 1 < args.size())
                        if (args[roleIdx + 1].unquoted().equalsIgnoreCase ("effect"))
                            role = ms::engine::PluginRole::effect;
                    const int code = ms::engine::runPluginHostWorker (
                        args[pipeIdx + 1].unquoted(),
                        juce::File (args[fileIdx + 1].unquoted()),
                        role);
                    setApplicationReturnValue (code);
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
                    const auto text = ms::app::buildinfo::cliVersionLine (ms::app::applog::currentBuildInfo()) + "\n";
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
            // Release builds require MS_ALLOW_CRASH_TEST=1 so a stray flag cannot crash a session.
            #if defined (NDEBUG) && ! defined (MS_ENABLE_CRASH_TEST)
            const bool allowCrashTest = juce::SystemStats::getEnvironmentVariable ("MS_ALLOW_CRASH_TEST", {}) == "1";
            #else
            const bool allowCrashTest = true;
            #endif
            if (allowCrashTest && commandLine.contains ("--crash-test"))
                juce::Timer::callAfterDelay (1500, [] { volatile int* nowhere = nullptr; *nowhere = 1; });
            juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
            content = new ms::app::MainComponent();
            mainWindow = std::make_unique<MainWindow> (
                ms::app::buildinfo::windowTitle ("Untitled song", false, ms::app::applog::currentBuildInfo()), content);

            // --screenshots <folder>: save one PNG per view and quit (docs, reviews, CI).
            const auto args = juce::StringArray::fromTokens (commandLine, true);

            // --render <file.wav>: export the demo song (or a given .mssong file) offline and quit.
            if (const auto r = args.indexOf ("--render"); r >= 0 && r + 1 < args.size())
            {
                const juce::File target (juce::File::getCurrentWorkingDirectory().getChildFile (args[r + 1].unquoted()));
                juce::File songArg;
                for (int idx = 0; idx < args.size(); ++idx)
                {
                    if (idx == r || idx == r + 1)
                        continue;
                    const auto& a = args[idx];
                    const juce::File candidate (juce::File::getCurrentWorkingDirectory().getChildFile (a.unquoted()));
                    if (! a.startsWith ("-") && candidate.hasFileExtension ("mssong") && candidate.existsAsFile())
                    {
                        songArg = candidate;
                        break;
                    }
                }
                juce::MessageManager::callAsync ([this, target, songArg]
                {
                    if (songArg.existsAsFile())
                    {
                        if (const auto opened = content->getStudio().openFrom (songArg); opened.failed())
                        {
                            std::fprintf (stderr, "Open failed: %s\n", opened.message().c_str());
                            quit();
                            return;
                        }
                    }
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
