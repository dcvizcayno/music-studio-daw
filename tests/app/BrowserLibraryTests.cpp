#include <BrowserLibrary.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms::app::browser;

namespace
{
    bool finds (const juce::String& query, juce::StringArray fields) { return Query::parse (query).matches (fields); }

    struct TempFolder
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("ms-browser-tests-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
        TempFolder() { dir.createDirectory(); }
        ~TempFolder() { dir.deleteRecursively(); }
    };
}

TEST_CASE ("Wildcards match whole text, ignoring case", "[browser]")
{
    CHECK (wildcardMatch ("kick*", "Kick 808"));
    CHECK_FALSE (wildcardMatch ("kick*", "Big kick"));
    CHECK (wildcardMatch ("*kick*", "Big KICK hard"));
    CHECK (wildcardMatch ("*.wav", "snare.wav"));
    CHECK_FALSE (wildcardMatch ("*.wav", "snare.wave"));
    CHECK (wildcardMatch ("hat_0?", "Hat_01"));
    CHECK_FALSE (wildcardMatch ("hat_0?", "Hat_012"));
    CHECK (wildcardMatch ("*", ""));
    CHECK (wildcardMatch ("a*b*c", "aXXbYYc"));
    CHECK (wildcardMatch ("caf?", juce::String::fromUTF8 ("caf\xc3\xa9")));   // ? is one character, not one byte
}

TEST_CASE ("Search terms side by side must all match", "[browser]")
{
    CHECK (finds ("", { "anything" }));
    CHECK (finds ("kic", { "Big kick" }));
    CHECK (finds ("kick 808", { "Kick 808 long" }));
    CHECK_FALSE (finds ("kick 808", { "Kick 909" }));
    CHECK (finds ("kick AND 808", { "Kick", "808" }));   // terms may match different fields
    CHECK (finds ("kick & 808", { "kick 808" }));
}

TEST_CASE ("OR gives alternatives; AND binds tighter", "[browser]")
{
    CHECK (finds ("snare OR clap", { "Clap tight" }));
    CHECK (finds ("snare | clap", { "Snare" }));
    CHECK (finds ("snare|clap", { "clap" }));
    CHECK_FALSE (finds ("snare OR clap", { "Kick" }));
    CHECK (finds ("kick 808 OR clap", { "Clap" }));
    CHECK_FALSE (finds ("kick 808 OR clap", { "Kick 909" }));
    CHECK (finds ("OR kick OR", { "kick" }));   // stray keywords are ignored
}

TEST_CASE ("NOT, - and ! exclude a term", "[browser]")
{
    CHECK (finds ("kick -loop", { "Kick one shot" }));
    CHECK_FALSE (finds ("kick -loop", { "Kick loop 120" }));
    CHECK_FALSE (finds ("kick NOT 808", { "Kick 808" }));
    CHECK (finds ("kick !808", { "Kick 909" }));
    CHECK (finds ("NOT loop", { "Snare" }));
    CHECK_FALSE (finds ("NOT NOT loop", { "Snare" }));   // two NOTs cancel
}

TEST_CASE ("Wildcard terms match a whole field or one of its words", "[browser]")
{
    CHECK (finds ("kick*", { "Big kick_hard" }));          // the word "kick" starts with kick
    CHECK_FALSE (finds ("kick*", { "Bigkick" }));
    CHECK (finds ("*.wav", { "snare 01.wav" }));
    CHECK (finds ("80?", { "Kick 808" }));
    CHECK (finds ("\"open hat\"", { "Open hat long" }));
    CHECK_FALSE (finds ("\"open hat\"", { "Hat open" }));
    CHECK (finds ("\"a*b\"", { "x a*b y" }));               // quoted: * is a plain character
}

TEST_CASE ("Keywords are only keywords in capitals", "[browser]")
{
    CHECK (finds ("rock and roll", { "Rock and roll drums" }));
    CHECK_FALSE (finds ("rock and roll", { "Rock drums" }));   // "and" is a term here
    CHECK (finds ("rock or", { "rock or roll" }));
}

TEST_CASE ("Tags are trimmed, kept in order, without repeats", "[browser]")
{
    const auto tags = parseTags (" dark, Kick ,,kick, 808 ");
    REQUIRE (tags.size() == 3);
    CHECK (tags[0] == "dark");
    CHECK (tags[1] == "Kick");
    CHECK (tags[2] == "808");
}

TEST_CASE ("Starred items and tags survive a save and load", "[browser]")
{
    TempFolder temp;
    const auto file = temp.dir.getChildFile ("sub/browser.json");

    Library lib;
    CHECK_FALSE (lib.isDirty());
    lib.setStarred ("audio:/samples/kick.wav", true);
    lib.toggleStarred ("plugin:/plugins/Synth.vst3");
    lib.toggleStarred ("builtin:kick");
    lib.toggleStarred ("builtin:kick");   // off again
    lib.setTags ("audio:/samples/kick.wav", { "dark", "808" });
    lib.setTags ("preset:/p/a.mspreset", { "pad" });
    CHECK (lib.isDirty());
    REQUIRE (lib.save (file));
    CHECK_FALSE (lib.isDirty());

    const auto back = Library::load (file);
    CHECK (back.isStarred ("audio:/samples/kick.wav"));
    CHECK (back.isStarred ("plugin:/plugins/Synth.vst3"));
    CHECK_FALSE (back.isStarred ("builtin:kick"));
    CHECK (back.starredKeys().size() == 2);
    CHECK (back.tags ("audio:/samples/kick.wav") == juce::StringArray { "dark", "808" });
    CHECK (back.allTags() == juce::StringArray { "808", "dark", "pad" });
    CHECK_FALSE (back.isDirty());

    auto edited = back;
    edited.setTags ("preset:/p/a.mspreset", {});
    CHECK (edited.isDirty());
    CHECK (edited.tags ("preset:/p/a.mspreset").isEmpty());
}

TEST_CASE ("A missing or broken library file gives an empty library", "[browser]")
{
    TempFolder temp;
    CHECK (Library::load (temp.dir.getChildFile ("none.json")).starredKeys().empty());
    const auto broken = temp.dir.getChildFile ("broken.json");
    broken.replaceWithText ("{ not json");
    CHECK (Library::load (broken).starredKeys().empty());
    broken.replaceWithText (R"({"starred": [1, "", "audio:/a.wav"], "tags": {"audio:/a.wav": ["x", 3]}})");
    const auto lib = Library::load (broken);
    CHECK (lib.starredKeys().size() == 1);
    CHECK (lib.tags ("audio:/a.wav") == juce::StringArray { "x" });
}

TEST_CASE ("Presets round-trip a plugin's state", "[browser]")
{
    TempFolder temp;
    const auto folder = presetsFolder (temp.dir);
    CHECK (folder == temp.dir.getChildFile ("Presets"));

    Preset meta;
    meta.name = "Wide: pad/1";
    meta.pluginName = "Test Synth";
    meta.pluginPath = "/plugins/Test Synth.vst3";
    meta.pluginFormat = "VST3";
    meta.instrument = true;
    const std::vector<std::uint8_t> state { 0, 1, 2, 250, 255, 7 };

    juce::String error;
    const auto file = savePreset (folder, meta, state, error);
    INFO (error);
    REQUIRE (file.existsAsFile());
    CHECK (file.getParentDirectory().getFileName() == "Test Synth");
    CHECK (file.getFileName() == "Wide- pad-1.mspreset");

    std::vector<std::uint8_t> back;
    const auto read = readPreset (file, back, error);
    REQUIRE (read.has_value());
    CHECK (back == state);
    CHECK (read->name == "Wide: pad/1");   // the file name is made safe, the name is kept
    CHECK (read->pluginName == "Test Synth");
    CHECK (read->pluginPath == "/plugins/Test Synth.vst3");
    CHECK (read->pluginFormat == "VST3");
    CHECK (read->instrument);

    // Saving the same name again replaces it.
    const std::vector<std::uint8_t> newer { 9, 9 };
    savePreset (folder, meta, newer, error);
    (void) readPreset (file, back, error);
    CHECK (back == newer);
}

TEST_CASE ("Bad presets are refused with a reason", "[browser]")
{
    TempFolder temp;
    juce::String error;
    Preset meta;
    meta.name = "x";
    meta.pluginName = "P";
    CHECK (savePreset (temp.dir, meta, {}, error) == juce::File());
    CHECK (error.isNotEmpty());
    meta.name = "  ";
    CHECK (savePreset (temp.dir, meta, { 1 }, error) == juce::File());
    CHECK (error.isNotEmpty());

    std::vector<std::uint8_t> state;
    const auto notPreset = temp.dir.getChildFile ("x.mspreset");
    notPreset.replaceWithText (R"({"format": "something else"})");
    CHECK_FALSE (readPreset (notPreset, state, error).has_value());
    CHECK (error.contains ("not a Music Studio preset"));
    notPreset.replaceWithText (R"({"format": "Music Studio preset", "version": 99, "state": "AAEC"})");
    CHECK_FALSE (readPreset (notPreset, state, error).has_value());
    CHECK (error.contains ("newer"));
    notPreset.replaceWithText (R"({"format": "Music Studio preset", "version": 1, "state": ""})");
    CHECK_FALSE (readPreset (notPreset, state, error).has_value());
    CHECK_FALSE (readPreset (temp.dir.getChildFile ("missing.mspreset"), state, error).has_value());
}

TEST_CASE ("Presets are found by plugin, sorted", "[browser]")
{
    TempFolder temp;
    const auto folder = presetsFolder (temp.dir);
    juce::String error;
    auto save = [&] (const char* plugin, const char* path, const char* name)
    {
        Preset p;
        p.name = name;
        p.pluginName = plugin;
        p.pluginPath = path;
        savePreset (folder, p, { 1, 2, 3 }, error);
    };
    save ("Zeta", "/z.clap", "Lead 10");
    save ("Alpha", "/a.vst3", "Lead 2");
    save ("Alpha", "/a.vst3", "Lead 10");
    folder.getChildFile ("Alpha/broken.mspreset").replaceWithText ("nope");

    const auto all = findPresets (folder);
    REQUIRE (all.size() == 3);
    CHECK (all[0].pluginName == "Alpha");
    CHECK (all[0].name == "Lead 2");    // natural order: 2 before 10
    CHECK (all[1].name == "Lead 10");
    CHECK (all[2].pluginName == "Zeta");

    const auto alpha = findPresets (folder, "/a.vst3");
    CHECK (alpha.size() == 2);
    CHECK (findPresets (temp.dir.getChildFile ("nothing")).empty());
}

TEST_CASE ("Safe file names never hold path characters", "[browser]")
{
    CHECK (safeFileName ("a/b\\c:d*e?f\"g<h>i|j") == "a-b-c-d-e-f-g-h-i-j");
    CHECK (safeFileName ("  ...  ") == "Untitled");
    CHECK (safeFileName ("..hidden.") == "hidden");
    CHECK (safeFileName (juce::String::repeatedString ("x", 300)).length() == 120);
}

TEST_CASE ("Sample stepping moves one entry and stops at the ends", "[browser]")
{
    CHECK (stepIndex (-1, 1, 5) == 0);
    CHECK (stepIndex (-1, -1, 5) == 4);
    CHECK (stepIndex (2, 1, 5) == 3);
    CHECK (stepIndex (2, -1, 5) == 1);
    CHECK (stepIndex (4, 1, 5) == 4);
    CHECK (stepIndex (0, -1, 5) == 0);
    CHECK (stepIndex (9, 1, 5) == 0);   // out of range starts over
    CHECK (stepIndex (0, 1, 0) == -1);
}
