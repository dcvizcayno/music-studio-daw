#include "BuildInfo.h"

namespace ms::app::buildinfo
{
    juce::String currentPlatform()
    {
       #if JUCE_WINDOWS
        return "Windows";
       #elif JUCE_MAC
        return "macOS";
       #elif JUCE_LINUX
        return "Linux";
       #else
        return "Desktop";
       #endif
    }

    BuildInfo current (const juce::String& packageKind)
    {
        BuildInfo info;
        info.productVersion = juce::String::fromUTF8 (productVersionString()).trim();
        if (info.productVersion.isEmpty())
            info.productVersion = "0.0.0";
        info.buildNumber = buildNumberValue();
        info.buildAttempt = buildAttemptValue();
        info.revision = juce::String::fromUTF8 (buildId()).trim();
        if (info.revision.isEmpty())
            info.revision = "unknown";
        info.mergeRevision = juce::String::fromUTF8 (mergeCommitString()).trim();
        info.buildType = juce::String::fromUTF8 (buildKindString()).trim();
        if (info.buildType.isEmpty())
            info.buildType = info.buildNumber > 0 ? "CI" : "Local";
        info.platform = currentPlatform();
        info.packageKind = packageKind.trim();
        return info;
    }

    juce::String shortBuildLabel (const BuildInfo& info)
    {
        if (info.isCiBuild())
        {
            juce::String label = "Build " + juce::String (info.buildNumber);
            if (info.buildAttempt > 1)
                label << "." << info.buildAttempt;
            return label;
        }
        if (info.hasKnownRevision())
            return juce::String::fromUTF8 ("Local build \xc2\xb7 ") + info.revision;
        return "Local build";
    }

    juce::String windowTitle (const juce::String& songTitle, bool isDirty, const BuildInfo& info)
    {
        const auto name = songTitle.trim().isNotEmpty() ? songTitle.trim() : juce::String ("Untitled song");
        return name + (isDirty ? " *" : "") + " | Mr Music Studio v" + info.productVersion
             + " (" + shortBuildLabel (info) + ")";
    }

    juce::String describeBuild (const BuildInfo& info)
    {
        juce::StringArray parts;
        if (info.isCiBuild())
        {
            parts.add ("Build " + juce::String (info.buildNumber));
            if (info.buildAttempt > 0)
                parts.add ("attempt " + juce::String (info.buildAttempt));
        }
        else
        {
            parts.add ("Local build");
        }

        const auto rev = info.revision.trim().isNotEmpty() ? info.revision.trim() : juce::String ("unknown");
        // Keep "build <rev>, <packageKind>" adjacent so packaging smoke tests match cleanly.
        juce::String revToken = "build " + rev;
        if (info.packageKind.isNotEmpty())
            revToken << ", " << info.packageKind;
        parts.add (revToken);

        return info.productVersion + " (" + parts.joinIntoString (", ") + ")";
    }

    juce::String cliVersionLine (const BuildInfo& info)
    {
        return "Mr Music Studio " + describeBuild (info);
    }

    juce::String aboutTitle (const BuildInfo& info)
    {
        return "Mr Music Studio v" + info.productVersion + " (" + shortBuildLabel (info) + ")";
    }

    juce::String copyableBuildInfo (const BuildInfo& info, const juce::String& osDetails)
    {
        juce::String out;
        out << "Product: Mr Music Studio\n";
        out << "Version: " << info.productVersion << "\n";
        if (info.isCiBuild())
        {
            out << "Build number: " << info.buildNumber;
            if (info.buildAttempt > 0)
                out << " (attempt " << info.buildAttempt << ")";
            out << "\n";
        }
        else
        {
            out << "Build number: Local build\n";
        }
        out << "Revision: " << (info.revision.isNotEmpty() ? info.revision : juce::String ("unknown")) << "\n";
        if (info.mergeRevision.isNotEmpty() && info.mergeRevision != info.revision)
            out << "Merge test revision: " << info.mergeRevision << "\n";
        out << "Build type: " << (info.buildType.isNotEmpty() ? info.buildType : juce::String ("Local")) << "\n";
        out << "Platform: " << (info.platform.isNotEmpty() ? info.platform : currentPlatform());
        if (osDetails.trim().isNotEmpty())
            out << " (" << osDetails.trim() << ")";
        out << "\n";
        out << "Package: " << (info.packageKind.isNotEmpty() ? info.packageKind : juce::String ("development")) << "\n";
        return out.trimEnd();
    }
}
