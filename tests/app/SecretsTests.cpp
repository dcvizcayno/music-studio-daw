// Stored credentials (audit H8): encrypted at rest on Windows, private folder and file elsewhere.
#include <Secrets.h>

#include <catch2/catch_test_macros.hpp>

#if ! JUCE_WINDOWS
 #include <sys/stat.h>
#endif

using namespace ms::app;

namespace
{
    struct TempSettings
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("ms-secrets-tests-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
        juce::File file = dir.getChildFile ("Music Studio").getChildFile ("assistant.settings");
        ~TempSettings() { dir.deleteRecursively(); }

        std::unique_ptr<juce::PropertiesFile> open() const
        {
            juce::PropertiesFile::Options o;
            o.storageFormat = juce::PropertiesFile::storeAsXML;
            return std::make_unique<juce::PropertiesFile> (file, o);
        }
    };

    const juce::String key = "sk-ant-test-0123456789abcdef";
}

TEST_CASE ("A stored key reads back, and the file never holds it as plain text where it can be encrypted", "[setup][secrets]")
{
    TempSettings t;
    {
        auto props = t.open();
        secrets::write (*props, "apiKey", key);
        REQUIRE (secrets::save (*props));
    }
    auto props = t.open();
    CHECK (secrets::read (*props, "apiKey") == key);
    CHECK_FALSE (secrets::needsMigration (*props, "apiKey"));
    const auto text = t.file.loadFileAsString();
    if (secrets::encryptsAtRest())
        CHECK_FALSE (text.contains (key));

    // Removing the key leaves neither copy behind.
    secrets::write (*props, "apiKey", {});
    REQUIRE (secrets::save (*props));
    CHECK (secrets::read (*t.open(), "apiKey").isEmpty());
    CHECK_FALSE (t.file.loadFileAsString().contains ("apiKey"));
}

TEST_CASE ("A plain key from an earlier version still reads, and is moved where it can be encrypted", "[setup][secrets]")
{
    TempSettings t;
    auto props = t.open();
    props->setValue ("apiKey", key);   // what versions before audit H8 wrote
    CHECK (secrets::read (*props, "apiKey") == key);
    CHECK (secrets::needsMigration (*props, "apiKey") == secrets::encryptsAtRest());

    secrets::write (*props, "apiKey", secrets::read (*props, "apiKey"));
    CHECK (secrets::read (*props, "apiKey") == key);
    CHECK_FALSE (secrets::needsMigration (*props, "apiKey"));
}

TEST_CASE ("Encrypted keys round-trip, and damaged ones read as empty", "[setup][secrets]")
{
    if (! secrets::encryptsAtRest())
    {
        CHECK (secrets::protect (key).isEmpty());
        CHECK (secrets::unprotect ("anything").isEmpty());
        return;
    }
    const auto sealed = secrets::protect (key);
    REQUIRE (sealed.isNotEmpty());
    CHECK_FALSE (sealed.contains (key));
    CHECK (secrets::unprotect (sealed) == key);
    CHECK (secrets::unprotect ("bm90IGEgcmVhbCBibG9i").isEmpty());   // valid base64, not a DPAPI blob
    CHECK (secrets::unprotect ("%%%").isEmpty());
}

#if ! JUCE_WINDOWS
TEST_CASE ("The settings folder and file are private to the user before and after saving", "[setup][secrets]")
{
    TempSettings t;
    auto props = t.open();
    secrets::write (*props, "apiKey", key);
    REQUIRE (secrets::save (*props));

    struct stat folder {}, file {};
    REQUIRE (::stat (t.file.getParentDirectory().getFullPathName().toRawUTF8(), &folder) == 0);
    REQUIRE (::stat (t.file.getFullPathName().toRawUTF8(), &file) == 0);
    CHECK ((folder.st_mode & 0777) == 0700);
    CHECK ((file.st_mode & 0777) == 0600);
}
#endif
