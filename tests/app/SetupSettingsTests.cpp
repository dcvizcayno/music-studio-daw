#include <SetupSettings.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace ms::app::setup;

namespace
{
    struct TempDir
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("ms-setup-tests-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
        TempDir() { dir.createDirectory(); }
        ~TempDir() { dir.deleteRecursively(); }
    };
}

TEST_CASE ("New users save songs in Documents; earlier users keep their songs folder", "[setup]")
{
    TempDir t;
    const auto documents = t.dir.getChildFile ("Documents");
    const auto earlier = t.dir.getChildFile ("Music/Music Studio/Songs");
    CHECK (defaultSongsFolder (documents, earlier) == documents.getChildFile ("Music Studio/Songs"));

    earlier.createDirectory();
    CHECK (defaultSongsFolder (documents, earlier) == documents.getChildFile ("Music Studio/Songs"));   // empty: no reason to stay

    REQUIRE (earlier.getChildFile ("Demo.mssong").replaceWithText ("{}"));
    CHECK (defaultSongsFolder (documents, earlier) == earlier);
}

TEST_CASE ("Folder lists drop blanks, relative paths and repeats", "[setup]")
{
    TempDir t;
    const auto a = t.dir.getChildFile ("A").getFullPathName();
    const auto b = t.dir.getChildFile ("B").getFullPathName();
    const auto list = splitFolders (a + "\n\n  " + b + "  \nrelative/path\n" + a);
    REQUIRE (list.size() == 2);
    CHECK (list[0] == a);
    CHECK (list[1] == b);
    CHECK (splitFolders (joinFolders (list)) == list);
}

TEST_CASE ("Adding folders refuses repeats, sub-folders, missing folders and the program folder", "[setup]")
{
    TempDir t;
    const auto samples = t.dir.getChildFile ("Samples");
    const auto drums = samples.getChildFile ("Drums");
    const auto program = t.dir.getChildFile ("Program");
    drums.createDirectory();
    program.getChildFile ("Sub").createDirectory();

    juce::StringArray list;
    CHECK (addFolder (list, samples, program).isEmpty());
    CHECK (list.size() == 1);
    CHECK (addFolder (list, samples, program).isNotEmpty());
    CHECK (addFolder (list, drums, program).isNotEmpty());
    CHECK (addFolder (list, t.dir.getChildFile ("Missing"), program).isNotEmpty());
    CHECK (addFolder (list, program.getChildFile ("Sub"), program).isNotEmpty());
    CHECK (list.size() == 1);
}

TEST_CASE ("Folders round-trip through the settings file", "[setup]")
{
    TempDir t;
    juce::PropertiesFile::Options o;
    o.applicationName = "app";
    o.filenameSuffix = ".settings";
    juce::PropertiesFile props (t.dir.getChildFile ("app.settings"), o);

    Folders f;
    f.songs = t.dir.getChildFile ("My Songs");
    f.samples.add (t.dir.getChildFile ("Loops").getFullPathName());
    f.plugins.add (t.dir.getChildFile ("VST").getFullPathName());
    saveFolders (props, f);

    const auto back = loadFolders (props);
    CHECK (back.songs == f.songs);
    CHECK (back.samples == f.samples);
    CHECK (back.plugins == f.plugins);

    f.songs = defaultSongsFolder();
    saveFolders (props, f);
    CHECK_FALSE (props.containsKey (key::songsFolder));   // the default is not pinned
    CHECK (loadFolders (props).songs == defaultSongsFolder());
}

TEST_CASE ("Buffer readouts and the wireless warning", "[setup]")
{
    CHECK (describeBuffer (512, 48000.0) == "512 samples (10.7 ms)");
    CHECK (describeBuffer (441, 44100.0) == "441 samples (10.0 ms)");
    CHECK (samplesToMs (256, 0.0) == 0.0);
    CHECK (looksWireless ("Headphones (AirPods Pro)"));
    CHECK (looksWireless ("Headset (Bluetooth Hands-Free Audio)"));
    CHECK_FALSE (looksWireless ("Focusrite USB ASIO"));
    CHECK_FALSE (looksWireless ("Speakers (Realtek(R) Audio)"));
}

TEST_CASE ("The performance check blames the right side", "[setup][performance]")
{
    ms::core::CallbackStats::Reading r;
    CHECK (describeLoad (r) == "-");

    r.callbacks = 1000;
    r.averageLoad = 0.27;
    r.p99Load = 0.32;
    r.maxLoad = 0.38;
    CHECK (describeLoad (r) == "average 27%   |   99% under 32%   |   longest 38%");
    CHECK (describeMisses (r) == "0 missed by Music Studio   |   0 started late by the system");
    CHECK (performanceVerdict (r, 0).startsWith ("Nothing wrong so far"));
    CHECK (performanceVerdict (r, 5).startsWith ("The mix went over 0 dBFS"));

    r.late = 2;
    r.worstDelayMs = 21.44;
    CHECK (describeMisses (r).endsWith ("2 started late by the system (worst 21.4 ms)"));
    CHECK (performanceVerdict (r, 0).startsWith ("The audio driver or the system"));

    r.missed = 1;
    const auto all = juce::StringArray::fromLines (performanceVerdict (r, 1));
    CHECK (all.size() == 3);
    CHECK (all[0].startsWith ("Music Studio was too slow"));
}

TEST_CASE ("A driver that allows less time than the buffer lasts gets its own advice", "[setup]")
{
    using namespace ms::app::setup;
    // The owner's interface: 2048 and 1024 samples at 48 kHz.
    CHECK (shortDriverDeadlineMs ("ASIO", 840, 2048, 48000.0) == Catch::Approx (17.5));
    CHECK (shortDriverDeadlineMs ("ASIO", 792, 1024, 48000.0) == Catch::Approx (16.5));
    CHECK (shortDriverDeadlineMs ("ASIO", 1024, 1024, 48000.0) == 0.0);
    CHECK (shortDriverDeadlineMs ("ASIO", 0, 1024, 48000.0) == 0.0);
    CHECK (shortDriverDeadlineMs ("CoreAudio", 100, 512, 48000.0) == 0.0);

    ms::core::CallbackStats::Reading r;
    r.callbacks = 1000;
    r.averageLoad = 0.31;
    r.p99Load = 0.47;
    r.maxLoad = 0.52;
    CHECK (performanceVerdict (r, 0, 16.5 / 21.3).startsWith ("Nothing wrong so far"));
    CHECK (performanceVerdict (r, 0, 17.5 / 42.7).contains ("try a shorter buffer"));
    CHECK (performanceVerdict (r, 0).startsWith ("Nothing wrong so far"));

    // Never both "longer" and "shorter".
    r.missed = 3;
    r.maxLoad = 1.2;
    CHECK_FALSE (performanceVerdict (r, 0, 0.4).contains ("longer buffer"));
    CHECK (performanceVerdict (r, 0).contains ("longer buffer"));
}

TEST_CASE ("Audio logger lengths snap to 1, 2, 5 or 10 minutes", "[setup][audiolog]")
{
    using ms::app::setup::validLogMinutes;
    CHECK (validLogMinutes (1) == 1);
    CHECK (validLogMinutes (2) == 2);
    CHECK (validLogMinutes (5) == 5);
    CHECK (validLogMinutes (10) == 10);
    CHECK (validLogMinutes (0) == 1);
    CHECK (validLogMinutes (4) == 5);
    CHECK (validLogMinutes (60) == 10);
    CHECK (validLogMinutes (-3) == 1);
}
