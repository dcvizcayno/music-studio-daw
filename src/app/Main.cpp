#include "MainComponent.h"
#include "AppLog.h"
#include "ThemeManager.h"
#include "ui/LookAndFeel.h"
#include "views/ViewUtils.h"

#include <ms/engine/PluginCatalog.h>
#include <ms/engine/PluginSandbox.h>
#include <ms/model/ThemeCodec.h>

#include <juce_gui_basics/juce_gui_basics.h>

namespace
{
    int runThemeManagerCliVerification (const juce::File& rootDir)
    {
        namespace th = ms::model::theme;
        juce::String log;
        auto emit = [&] (const juce::String& line) { log << line << "\n"; };
        auto finish = [&] (int code) -> int
        {
            std::fputs (log.toRawUTF8(), stdout);
            std::fflush (stdout);
            if (rootDir.isDirectory())
                (void) rootDir.getChildFile ("verify-theme-manager-report.txt").replaceWithText (log);
            return code;
        };

        if (rootDir == juce::File() || (! rootDir.isDirectory() && ! rootDir.createDirectory()))
        {
            emit ("TM-11 VERIFY: FAIL (could not create temp root directory)");
            return 2;
        }

        const auto profileA = rootDir.getChildFile ("profile-a");
        const auto profileB = rootDir.getChildFile ("profile-b");
        const auto exchange = rootDir.getChildFile ("exchange");
        (void) profileA.deleteRecursively();
        (void) profileB.deleteRecursively();
        (void) exchange.deleteRecursively();
        if (! profileA.createDirectory() || ! profileB.createDirectory() || ! exchange.createDirectory())
        {
            emit ("TM-11 VERIFY: FAIL (could not initialize clean profile directories)");
            return 3;
        }

        auto openSettings = [] (const juce::File& profileDir)
        {
            juce::PropertiesFile::Options opts;
            opts.applicationName = "app";
            opts.filenameSuffix = ".settings";
            return std::make_unique<juce::PropertiesFile> (profileDir.getChildFile ("app.settings"), opts);
        };

        // Step 1: Profile A clean init
        std::string droppedId;
        const auto portableFile = exchange.getChildFile ("midnight-mint-live.mrtheme.json");
        {
            auto settingsA = openSettings (profileA);
            ms::app::ThemeManager mgrA (profileA.getChildFile ("Themes"), settingsA.get());
            mgrA.initialize();
            const auto snapA0 = mgrA.snapshot();
            if (snapA0.entries.size() != 14u || snapA0.activeId != "studio-night")
            {
                emit ("TM-11 VERIFY: FAIL (Profile A clean init did not load 14 factory Looks + studio-night)");
                return 4;
            }
            emit ("[PASS] Profile A clean init: 14 factory Looks, active=studio-night");

            // Step 2: Externally drop a valid .mrtheme.json into Profile A Themes/User/ and live reload without restart
            th::ThemeDocument doc;
            for (const auto& f : ms::ui::factoryThemeDocuments())
                if (f.id == "high-contrast") { doc = f; break; }
            doc.id = th::generateUserThemeId();
            doc.revision = 1;
            doc.name = "Midnight Mint Live";
            doc.description = "Live clean-profile verification look";
            doc.creator = "TM-11 Verifier";
            doc.tags = { "dark", "mint", "tm11" };
            doc.colours["accent"] = 0xFF62E2C3u;
            doc.colours["accentSoft"] = 0x3362E2C3u;
            doc.colours["onAccent"] = ms::model::palette::textOn (0xFF62E2C3u);
            droppedId = doc.id;

            const auto droppedFile = mgrA.userThemesDir().getChildFile (juce::String::fromUTF8 (doc.id.c_str()) + ".mrtheme.json");
            if (! droppedFile.replaceWithText (juce::String::fromUTF8 (th::serializeThemeJson (doc).c_str())))
            {
                emit ("TM-11 VERIFY: FAIL (could not write external .mrtheme.json to Profile A)");
                return 5;
            }

            mgrA.pollWatchedDirectory (true);
            const auto foundA = mgrA.findEntry (droppedId);
            if (! foundA.has_value() || foundA->status != ms::app::ThemeManager::EntryStatus::ok)
            {
                emit ("TM-11 VERIFY: FAIL (Profile A live pollWatchedDirectory did not reload dropped theme)");
                return 6;
            }
            const auto applyA = mgrA.applyConfirmedLook (droppedId, true);
            if (! applyA.ok || mgrA.snapshot().activeId != droppedId || ms::ui::colour::accent != juce::Colour (0xFF62E2C3u))
            {
                emit ("TM-11 VERIFY: FAIL (Profile A applyConfirmedLook failed on live-reloaded theme)");
                return 6;
            }
            emit ("[PASS] Profile A live external drop + pollWatchedDirectory(true) + apply without restart: id=" + juce::String (droppedId));

            // Step 3: Export portable copy from Profile A
            const auto expRes = mgrA.exportSingleTheme (droppedId, portableFile);
            if (! expRes.ok || ! portableFile.existsAsFile())
            {
                emit ("TM-11 VERIFY: FAIL (Profile A portable export failed)");
                return 7;
            }
            emit ("[PASS] Profile A exported portable copy: " + portableFile.getFileName());
        }

        // Step 4: Profile B clean init -> analyze & import portable copy -> apply
        {
            auto settingsB = openSettings (profileB);
            ms::app::ThemeManager mgrB (profileB.getChildFile ("Themes"), settingsB.get());
            mgrB.initialize();
            if (mgrB.snapshot().entries.size() != 14u)
            {
                emit ("TM-11 VERIFY: FAIL (Profile B clean init expected 14 factory Looks)");
                return 8;
            }
            const auto planB = mgrB.analyzeImportFile (portableFile);
            if (! planB.hasAnyValid() || planB.items.size() != 1u
                || planB.items[0].action != ms::app::ThemeManager::ImportPlanItem::Action::importNew)
            {
                emit ("TM-11 VERIFY: FAIL (Profile B analyzeImportFile did not plan importNew)");
                return 8;
            }
            const auto commitB = mgrB.commitImportPlan (planB);
            if (! commitB.ok)
            {
                emit ("TM-11 VERIFY: FAIL (Profile B commitImportPlan failed)");
                return 8;
            }
            const auto applyB = mgrB.applyConfirmedLook (droppedId, true);
            if (! applyB.ok || mgrB.snapshot().activeId != droppedId)
            {
                emit ("TM-11 VERIFY: FAIL (Profile B applyConfirmedLook failed)");
                return 8;
            }
            emit ("[PASS] Profile B clean init + portable import + apply: id=" + juce::String (droppedId));
        }

        // Step 5: Simulate app upgrade re-init on BOTH Profile A and Profile B
        {
            auto settingsA2 = openSettings (profileA);
            ms::app::ThemeManager mgrA2 (profileA.getChildFile ("Themes"), settingsA2.get());
            mgrA2.initialize();
            const auto snapA2 = mgrA2.snapshot();

            auto settingsB2 = openSettings (profileB);
            ms::app::ThemeManager mgrB2 (profileB.getChildFile ("Themes"), settingsB2.get());
            mgrB2.initialize();
            const auto snapB2 = mgrB2.snapshot();

            if (snapA2.activeId != droppedId || snapA2.fallbackActive || snapA2.entries.size() != 15u
                || snapB2.activeId != droppedId || snapB2.fallbackActive || snapB2.entries.size() != 15u)
            {
                emit ("TM-11 VERIFY: FAIL (upgrade re-init did not preserve both profiles and 14+1 Looks)");
                return 9;
            }
            emit ("[PASS] Upgrade re-init verified on Profile A (15 Looks) and Profile B (15 Looks): activeId preserved, fallbackActive=false");
        }

        emit ("TM-11 VERIFY: PASS (clean-profile live reload, portable exchange, and upgrade survival verified)");
        return finish (0);
    }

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
                // --verify-theme-manager <temp_root_dir>: live clean-profile TM-11 verification
                // (Profile A clean init -> external drop -> live poll reload -> portable export ->
                // Profile B import -> upgrade re-init on both profiles; zero %APPDATA% writes).
                if (const auto vt = args.indexOf ("--verify-theme-manager"); vt >= 0 && vt + 1 < args.size())
                {
                    const juce::File targetDir (juce::File::getCurrentWorkingDirectory().getChildFile (args[vt + 1].unquoted()));
                    const int rc = runThemeManagerCliVerification (targetDir);
                    setApplicationReturnValue (rc);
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
                // --verify-theme-manager <temp_root_dir>: live clean-profile TM-11 verification
                // (Profile A clean init -> external drop -> live poll reload -> portable export ->
                // Profile B import -> upgrade re-init on both profiles; zero %APPDATA% writes).
                if (const auto vt = args.indexOf ("--verify-theme-manager"); vt >= 0 && vt + 1 < args.size())
                {
                    const juce::File targetDir (juce::File::getCurrentWorkingDirectory().getChildFile (args[vt + 1].unquoted()));
                    const int rc = runThemeManagerCliVerification (targetDir);
                    setApplicationReturnValue (rc);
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
                // --verify-theme-manager <temp_root_dir>: live clean-profile TM-11 verification
                // (Profile A clean init -> external drop -> live poll reload -> portable export ->
                // Profile B import -> upgrade re-init on both profiles; zero %APPDATA% writes).
                if (const auto vt = args.indexOf ("--verify-theme-manager"); vt >= 0 && vt + 1 < args.size())
                {
                    const juce::File targetDir (juce::File::getCurrentWorkingDirectory().getChildFile (args[vt + 1].unquoted()));
                    const int rc = runThemeManagerCliVerification (targetDir);
                    setApplicationReturnValue (rc);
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
