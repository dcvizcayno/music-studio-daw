#include <catch2/catch_test_macros.hpp>

#include "BuildInfo.h"

using namespace ms::app;

TEST_CASE ("FIX-01: Two CI runs with the same product version show distinct build numbers and attempts",
           "[buildinfo][fix01]")
{
    BuildInfo runA;
    runA.productVersion = "0.1.0";
    runA.buildNumber = 482;
    runA.buildAttempt = 1;
    runA.revision = "a283865";
    runA.buildType = "CI";
    runA.platform = "Windows";
    runA.packageKind = "installed";

    BuildInfo runB = runA;
    runB.buildNumber = 483;
    runB.revision = "b91c0de";

    BuildInfo rerunA = runA;
    rerunA.buildAttempt = 2;

    CHECK (buildinfo::shortBuildLabel (runA) == "Build 482");
    CHECK (buildinfo::shortBuildLabel (runB) == "Build 483");
    CHECK (buildinfo::shortBuildLabel (runA) != buildinfo::shortBuildLabel (runB));

    // A rerun keeps the build number and reports the attempt in title/CLI/diagnostics.
    CHECK (buildinfo::shortBuildLabel (rerunA) == "Build 482.2");
    CHECK (buildinfo::cliVersionLine (rerunA).contains ("Build 482"));
    CHECK (buildinfo::cliVersionLine (rerunA).contains ("attempt 2"));
    CHECK (buildinfo::copyableBuildInfo (rerunA).contains ("Build number: 482 (attempt 2)"));

    // Machine-readable tokens for packaging smoke tests remain intact.
    CHECK (buildinfo::cliVersionLine (runA).contains ("build a283865, installed"));
    CHECK (buildinfo::cliVersionLine (runA).startsWith ("Mr Music Studio 0.1.0 ("));
}

TEST_CASE ("FIX-01: Local builds with and without Git format cleanly and never show fake build numbers",
           "[buildinfo][fix01]")
{
    BuildInfo localGit;
    localGit.productVersion = "0.1.0";
    localGit.buildNumber = 0;
    localGit.buildAttempt = 0;
    localGit.revision = "a283865";
    localGit.buildType = "Local";
    localGit.platform = "Linux";

    CHECK (buildinfo::shortBuildLabel (localGit) == juce::String::fromUTF8 ("Local build \xc2\xb7 a283865"));
    CHECK (buildinfo::cliVersionLine (localGit).contains ("Local build"));
    CHECK (buildinfo::cliVersionLine (localGit).contains ("build a283865"));
    CHECK_FALSE (buildinfo::cliVersionLine (localGit).contains ("Build 0"));

    // Source archive without .git
    BuildInfo noGit = localGit;
    noGit.revision = "unknown";
    CHECK (buildinfo::shortBuildLabel (noGit) == "Local build");
    CHECK (buildinfo::windowTitle ("Untitled song", false, noGit) == "Untitled song | Mr Music Studio v0.1.0 (Local build)");
    CHECK (buildinfo::copyableBuildInfo (noGit).contains ("Revision: unknown"));
}

TEST_CASE ("FIX-01: Shared window title preserves build label and unsaved marker across song lifecycle",
           "[buildinfo][fix01]")
{
    BuildInfo ci;
    ci.productVersion = "0.1.0";
    ci.buildNumber = 482;
    ci.buildAttempt = 1;
    ci.revision = "1a2b3c4";
    ci.buildType = "CI";
    ci.platform = "macOS";
    ci.packageKind = "bundle";

    // New song
    CHECK (buildinfo::windowTitle ("Untitled song", false, ci) == "Untitled song | Mr Music Studio v0.1.0 (Build 482)");
    // Empty title falls back cleanly
    CHECK (buildinfo::windowTitle ("   ", false, ci) == "Untitled song | Mr Music Studio v0.1.0 (Build 482)");
    // Dirty edit
    CHECK (buildinfo::windowTitle ("Slipping Like Sand", true, ci) == "Slipping Like Sand * | Mr Music Studio v0.1.0 (Build 482)");
    // Saved
    CHECK (buildinfo::windowTitle ("Slipping Like Sand", false, ci) == "Slipping Like Sand | Mr Music Studio v0.1.0 (Build 482)");
    // Renamed
    CHECK (buildinfo::windowTitle ("Slipping Like Sand (Final)", false, ci) == "Slipping Like Sand (Final) | Mr Music Studio v0.1.0 (Build 482)");
}

TEST_CASE ("FIX-01: About and Copy build info distinguish merge-test revision and omit user paths, song data and secrets",
           "[buildinfo][fix01]")
{
    BuildInfo prMerge;
    prMerge.productVersion = "0.1.0";
    prMerge.buildNumber = 510;
    prMerge.buildAttempt = 1;
    prMerge.revision = "abc1234";
    prMerge.mergeRevision = "def5678";
    prMerge.buildType = "CI";
    prMerge.platform = "Windows";
    prMerge.packageKind = "portable";

    const auto diag = buildinfo::copyableBuildInfo (prMerge, "Windows 11");
    CHECK (diag.contains ("Product: Mr Music Studio"));
    CHECK (diag.contains ("Version: 0.1.0"));
    CHECK (diag.contains ("Build number: 510 (attempt 1)"));
    CHECK (diag.contains ("Revision: abc1234"));
    CHECK (diag.contains ("Merge test revision: def5678"));
    CHECK (diag.contains ("Build type: CI"));
    CHECK (diag.contains ("Platform: Windows (Windows 11)"));
    CHECK (diag.contains ("Package: portable"));
    CHECK_FALSE (diag.contains ("C:\\Users"));
    CHECK_FALSE (diag.contains ("/home/"));
    CHECK_FALSE (diag.contains ("sk-ant-"));
    CHECK_FALSE (diag.contains ("Slipping Like Sand"));

    // Generated runtime BuildInfo from BuildId.cpp is well-formed and non-empty
    const auto live = buildinfo::current ("local");
    CHECK (live.productVersion.isNotEmpty());
    CHECK (live.revision.isNotEmpty());
    CHECK (live.platform.isNotEmpty());
}
