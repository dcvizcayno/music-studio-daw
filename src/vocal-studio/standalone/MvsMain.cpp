#include "MvsMainWindow.h"
#include "MvsPresetFormat.h"
#include "MvsProductInfo.h"
#include "MvsSessionFormat.h"
#include "MvsStandaloneEngine.h"

#include <ms/dsp/BuiltInPresets.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <vector>

namespace ms::mvs
{
    namespace
    {
        std::string formatVersionReport()
        {
            std::ostringstream os;
            os << "product=" << productName << "\n";
            os << "publisher=" << publisherName << "\n";
            os << "version=" << productVersionString() << "\n";
            os << "buildNumber=" << buildNumberValue() << "\n";
            os << "buildAttempt=" << buildAttemptValue() << "\n";
            os << "buildKind=" << buildKindString() << "\n";
            os << "commit=" << buildCommitString() << "\n";
            os << "timestamp=" << buildTimestampString() << "\n";
            os << "installMode=StandaloneDesktop\n";
            return os.str();
        }

        int runSelfTest()
        {
            // 1. Verify frozen 48-param manifest
            const auto& manifest = frozenParamManifest();
            if (static_cast<int> (manifest.size()) != totalPluginParamCount)
            {
                std::cerr << "SELF-TEST FAIL: manifest size != 48\n";
                return 1;
            }

            // 2. Verify 111 factory presets and 44 Mr. Soother presets
            const auto& mvsPresets = ms::dsp::builtInPresets (ms::dsp::EffectType::mrVocalStudio);
            if (mvsPresets.size() != 111)
            {
                std::cerr << "SELF-TEST FAIL: Mr. Vocal Studio preset count=" << mvsPresets.size() << " expected 111\n";
                return 2;
            }
            const auto& sootherPresets = ms::dsp::builtInPresets (ms::dsp::EffectType::mrSoother);
            if (sootherPresets.size() != 44)
            {
                std::cerr << "SELF-TEST FAIL: Mr. Soother preset count=" << sootherPresets.size() << " expected 44\n";
                return 3;
            }

            // 3. Verify DSP init & real-time block processing
            auto dsp = ms::dsp::mrVocalStudio::create();
            dsp->prepare (48000.0, 512);
            dsp->reset();
            std::vector<float> bufL (512, 0.0f), bufR (512, 0.0f);
            for (int i = 0; i < 512; ++i)
            {
                const float s = 0.2f * std::sin (2.0f * 3.14159265f * 220.0f * static_cast<float> (i) / 48000.0f);
                bufL[static_cast<size_t> (i)] = s;
                bufR[static_cast<size_t> (i)] = s;
            }
            dsp->process (bufL.data(), bufR.data(), 512, nullptr, nullptr, 120.0);
            for (float v : bufL)
            {
                if (! std::isfinite (v))
                {
                    std::cerr << "SELF-TEST FAIL: non-finite DSP output\n";
                    return 4;
                }
            }

            // 4. Verify .mvpreset round-trip & malformed rejection
            PresetFileData pIn {};
            pIn.id = "self-test";
            pIn.name = "Self Test Preset";
            pIn.rackState = ms::dsp::mrVocalStudio::defaultRackState();
            const std::string pJson = encodePresetJson (pIn);
            PresetFileData pOut {};
            if (! decodePresetJson (pJson, pOut) || pOut.name != pIn.name)
            {
                std::cerr << "SELF-TEST FAIL: .mvpreset round-trip failed\n";
                return 5;
            }
            PresetFileData badOut = pOut;
            if (decodePresetJson ("{\"format\":\"mvpreset\",\"schemaVersion\":99}", badOut) || badOut.name != pOut.name)
            {
                std::cerr << "SELF-TEST FAIL: future schema preset not rejected atomically\n";
                return 6;
            }

            // 5. Verify .mvsession round-trip
            SessionDocument sIn = makeDefaultSession();
            sIn.sessionName = "SelfTestSession";
            const std::string sJson = encodeSessionJson (sIn);
            SessionDocument sOut {};
            if (! decodeSessionJson (sJson, sOut) || sOut.sessionName != "SelfTestSession")
            {
                std::cerr << "SELF-TEST FAIL: .mvsession round-trip failed\n";
                return 7;
            }

            // 6. Verify headless engine + editor creation (no audio device needed)
            MvsStandaloneEngine engine;
            ui::MvsEditorComponent editor (engine);
            editor.setSize (ui::MvsEditorComponent::baseWidth, ui::MvsEditorComponent::baseHeight);
            editor.selectWorkspace (2);
            editor.selectWorkspace (5);
            editor.selectWorkspace (0);

            std::cout << "SELF-TEST PASS: DSP, 111 presets, 44 Soother presets, 48 params, codecs, and headless editor verified.\n";
            return 0;
        }
    }

    class MrVocalStudioApplication : public juce::JUCEApplication
    {
    public:
        const juce::String getApplicationName() override    { return productName; }
        const juce::String getApplicationVersion() override { return productVersionString(); }
        bool moreThanOneInstanceAllowed() override          { return false; }

        void initialise (const juce::String& commandLine) override
        {
            const auto args = juce::StringArray::fromTokens (commandLine, true);

            for (int i = 0; i < args.size(); ++i)
            {
                if (args[i] == "--version")
                {
                    const std::string report = formatVersionReport();
                    if (i + 1 < args.size() && ! args[i + 1].startsWith ("--"))
                    {
                        const auto outPath = std::filesystem::path (args[i + 1].unquoted().toStdString());
                        writeFileAtomic (outPath, report);
                    }
                    else
                    {
                        std::cout << report;
                    }
                    setApplicationReturnValue (0);
                    quit();
                    return;
                }
                if (args[i] == "--self-test")
                {
                    const int rc = runSelfTest();
                    setApplicationReturnValue (rc);
                    quit();
                    return;
                }
            }

            engine = std::make_unique<MvsStandaloneEngine>();
            engine->initializeAudioDevice (true);
            mainWindow = std::make_unique<MvsMainWindow> (*engine);
        }

        void shutdown() override
        {
            mainWindow.reset();
            if (engine)
            {
                engine->shutdownAudioDevice();
                engine.reset();
            }
        }

        void systemRequestedQuit() override
        {
            quit();
        }

    private:
        std::unique_ptr<MvsStandaloneEngine> engine;
        std::unique_ptr<MvsMainWindow> mainWindow;
    };
}

START_JUCE_APPLICATION (ms::mvs::MrVocalStudioApplication)
