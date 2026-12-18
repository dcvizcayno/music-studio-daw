#include "views/EffectPicker.h"

#include <ms/model/Project.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace ms;
using ms::app::EffectPicker;

namespace
{
    engine::PluginEntry makeEffectEntry (int index, const juce::String& namePrefix = "ThirdParty FX ",
                                         const juce::String& format = "VST3",
                                         const juce::String& vendor = "AuditDSP",
                                         bool isInstrument = false)
    {
        engine::PluginEntry e;
        const auto num = juce::String (index).paddedLeft ('0', 4);
        e.path = "C:/TestPlugins/" + format + "/" + namePrefix.trim().replace (" ", "_") + "_" + num + "." + format.toLowerCase();
        e.name = namePrefix + num;
        e.vendor = vendor;
        e.format = format;
        e.stableId = "audit." + format.toLowerCase() + "." + num;
        e.isInstrument = isInstrument;
        e.outcome = engine::ProbeOutcome::ok;
        e.presentOnDisk = true;
        return e;
    }

    engine::PluginCatalog makeCatalogWithEffects (int count)
    {
        engine::PluginCatalog cat;
        for (int i = 1; i <= count; ++i)
            cat.put (makeEffectEntry (i));
        return cat;
    }

    struct LaunchedPicker
    {
        juce::Component host;
        juce::Component anchor;
        std::unique_ptr<EffectPicker> picker;
        std::unique_ptr<juce::CallOutBox> box;

        LaunchedPicker (int hostW, int hostH, juce::Rectangle<int> anchorBounds,
                        std::function<void (EffectPicker::Choice)> onPick,
                        const engine::PluginCatalog* catalog,
                        const engine::PluginPolicy* policy,
                        bool asyncCallback = false)
        {
            host.setSize (hostW, hostH);
            anchor.setBounds (anchorBounds);
            host.addAndMakeVisible (anchor);

            picker = std::make_unique<EffectPicker> (std::move (onPick), catalog, policy);
            picker->setInvokeAsync (asyncCallback);
            const auto initial = EffectPicker::computePopupLayout (host.getLocalBounds(), anchorBounds, picker->resultCount());
            picker->setSize (initial.contentWidth, initial.contentHeight);
            box = std::make_unique<juce::CallOutBox> (*picker, initial.effectiveAnchorInHost, &host);
            picker->attachHost (&host, &anchor, anchor.getLocalBounds());
        }

        ~LaunchedPicker()
        {
            box.reset();
            picker.reset();
        }
    };
}

TEST_CASE ("EffectPicker exposes all built-in effects, seventh+ plugins, and pinned file action within 1280x720 and floating strip",
           "[effectPicker][regression]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto catalog = makeCatalogWithEffects (10);
    engine::PluginPolicy policy;

    // 1. Docked mixer at 1280 x 720, empty insert slot near bottom.
    {
        std::vector<EffectPicker::Choice> picked;
        LaunchedPicker launched (1280, 720, { 480, 640, 88, 20 },
                                 [&] (EffectPicker::Choice c) { picked.push_back (c); },
                                 &catalog, &policy);

        const int builtInCount = static_cast<int> (dsp::allEffectTypes.size());
        REQUIRE (launched.picker->resultCount() == builtInCount + 10);

        // Last built-in effect, 7th eligible third-party plugin, and 10th (last) plugin must all be present.
        const auto* lastBuiltIn = launched.picker->itemAt (builtInCount - 1);
        const auto* seventhPlugin = launched.picker->itemAt (builtInCount + 6);
        const auto* lastPlugin = launched.picker->itemAt (builtInCount + 9);
        REQUIRE (lastBuiltIn != nullptr);
        REQUIRE (lastBuiltIn->builtIn == dsp::allEffectTypes.back());
        REQUIRE (seventhPlugin != nullptr);
        CHECK (seventhPlugin->plugin.name == "ThirdParty FX 0007");
        REQUIRE (lastPlugin != nullptr);
        CHECK (lastPlugin->plugin.name == "ThirdParty FX 0010");

        // Popup bounds must stay completely inside the 1280x720 host and obey min(600, 70% of 720) = 504.
        CHECK (launched.host.getLocalBounds().contains (launched.box->getBounds()));
        CHECK (launched.picker->getHeight() <= 504);
        CHECK (launched.picker->getWidth() <= EffectPicker::preferredWidth);
        CHECK (launched.picker->isScrollableOverflow());

        // Header, scrollable list, and pinned Plugin file... footer must all stay reachable inside the host.
        const auto searchInHost = launched.host.getLocalArea (&launched.picker->searchEditor(), launched.picker->searchEditor().getLocalBounds());
        const auto listInHost   = launched.host.getLocalArea (&launched.picker->resultsList(),  launched.picker->resultsList().getLocalBounds());
        const auto fileInHost   = launched.host.getLocalArea (&launched.picker->pluginFileButton(), launched.picker->pluginFileButton().getLocalBounds());
        CHECK (launched.host.getLocalBounds().contains (searchInHost));
        CHECK (launched.host.getLocalBounds().contains (listInHost));
        CHECK (launched.host.getLocalBounds().contains (fileInHost));
        CHECK (searchInHost.getBottom() < listInHost.getY());
        CHECK (listInHost.getBottom() < fileInHost.getY());
        CHECK (listInHost.getHeight() >= EffectPicker::normalRowHeight);
    }

    // 2. Floating channel strip at 232 x 360 and resized down to minimum 232 x 260.
    {
        LaunchedPicker launched (232, 360, { 10, 170, 212, 22 },
                                 [] (EffectPicker::Choice) {},
                                 &catalog, &policy);
        CHECK (launched.host.getLocalBounds().contains (launched.box->getBounds()));
        CHECK (launched.picker->getWidth() <= 232);
        CHECK (launched.picker->getHeight() <= 360);
        CHECK (launched.picker->isCompactLayout());
        CHECK (launched.picker->resultsList().getHeight() >= EffectPicker::compactRowHeight);

        const auto fileInHost = launched.host.getLocalArea (&launched.picker->pluginFileButton(),
                                                            launched.picker->pluginFileButton().getLocalBounds());
        CHECK (launched.host.getLocalBounds().contains (fileInHost));

        // Shrink host to minimum FloatingStrip height (232 x 260) and verify live recalculation stays inside host.
        launched.host.setSize (232, 260);
        CHECK (launched.host.getLocalBounds().contains (launched.box->getBounds()));
        CHECK (launched.picker->resultsList().getHeight() >= EffectPicker::compactRowHeight);
        const auto fileAfterResize = launched.host.getLocalArea (&launched.picker->pluginFileButton(),
                                                                 launched.picker->pluginFileButton().getLocalBounds());
        CHECK (launched.host.getLocalBounds().contains (fileAfterResize));
    }
}

TEST_CASE ("EffectPicker handles 0, 1, 6, 7, 10, 50, 100, 500 and 1000 eligible plugins and enforces PluginPolicy",
           "[effectPicker][scale][policy]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const int builtInCount = static_cast<int> (dsp::allEffectTypes.size());

    for (const int n : { 0, 1, 6, 7, 10, 50, 100, 500, 1000 })
    {
        INFO ("eligible third-party plugins = " << n);
        auto catalog = makeCatalogWithEffects (n);

        // Add restricted / ineligible entries that must NEVER appear in EffectPicker:
        // 1. Instrument plugin
        catalog.put (makeEffectEntry (9001, "Hidden Synth ", "VST3", "SynthCo", true));
        // 2. Failed probe plugin
        auto failed = makeEffectEntry (9002, "Crashed FX ");
        failed.outcome = engine::ProbeOutcome::crash;
        failed.error = "crashed";
        catalog.put (failed);
        // 3. Policy-hidden, 4. Policy-disabled, 5. Policy-quarantined
        const auto hiddenE = makeEffectEntry (9003, "Policy Hidden FX ");
        const auto disabledE = makeEffectEntry (9004, "Policy Disabled FX ");
        const auto quarantinedE = makeEffectEntry (9005, "Policy Quarantined FX ");
        catalog.put (hiddenE);
        catalog.put (disabledE);
        catalog.put (quarantinedE);

        engine::PluginPolicy policy;
        policy.setHidden (hiddenE.path, true, hiddenE.stableId);
        policy.setDisabled (disabledE.path, true, disabledE.stableId);
        policy.quarantine (quarantinedE.path, engine::QuarantineReason::probeCrash, "crash", quarantinedE.stableId, 0, 0);

        LaunchedPicker launched (1280, 720, { 500, 620, 88, 20 },
                                 [] (EffectPicker::Choice) {},
                                 &catalog, &policy);

        REQUIRE (launched.picker->resultCount() == builtInCount + n);
        CHECK (launched.host.getLocalBounds().contains (launched.box->getBounds()));

        if (n >= 7)
        {
            const auto* seventh = launched.picker->itemAt (builtInCount + 6);
            REQUIRE (seventh != nullptr);
            CHECK (seventh->plugin.name == "ThirdParty FX 0007");
        }
        if (n >= 1)
        {
            const auto* last = launched.picker->itemAt (builtInCount + n - 1);
            REQUIRE (last != nullptr);
            CHECK (last->plugin.name == "ThirdParty FX " + juce::String (n).paddedLeft ('0', 4));
        }

        // Verify none of the restricted entries slipped through even when queried directly.
        launched.picker->setQuery ("Policy Hidden");
        CHECK (launched.picker->resultCount() == 0);
        launched.picker->setQuery ("Policy Disabled");
        CHECK (launched.picker->resultCount() == 0);
        launched.picker->setQuery ("Policy Quarantined");
        CHECK (launched.picker->resultCount() == 0);
        launched.picker->setQuery ("Crashed FX");
        CHECK (launched.picker->resultCount() == 0);
        launched.picker->setQuery ("Hidden Synth");
        CHECK (launched.picker->resultCount() == 0);
    }
}

TEST_CASE ("EffectPicker scrolls to final row, inserts exactly once on click or End+Enter, and routes to intended channel",
           "[effectPicker][interaction]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto catalog = makeCatalogWithEffects (25);
    engine::PluginPolicy policy;
    const int builtInCount = static_cast<int> (dsp::allEffectTypes.size());
    const int finalRow = builtInCount + 24;

    // 1. Scroll to bottom + list-relative click on final row -> inserts exact final plugin on target channel (once).
    {
        model::Project project;
        model::MixerChannel ch1;
        ch1.name = "Vocals";
        project.mixer.push_back (ch1);   // channel 1

        int callbackCount = 0;
        LaunchedPicker launched (1280, 720, { 480, 640, 88, 20 },
                                 [&] (EffectPicker::Choice c)
                                 {
                                     ++callbackCount;
                                     REQUIRE_FALSE (c.browse());
                                     REQUIRE (c.pluginPath.isNotEmpty());
                                     const auto fxId = project.addEffect (1, "plugin");
                                     if (auto* fx = project.findEffect (fxId))
                                         fx->pluginPath = c.pluginPath.toStdString();
                                 },
                                 &catalog, &policy);

        launched.picker->scrollToRow (finalRow);
        auto& list = launched.picker->resultsList();
        const auto rowPos = list.getRowPosition (finalRow, true);
        CHECK (list.getLocalBounds().intersects (rowPos));

        // Simulate clicking the visible scrolled final row at its center.
        const auto clickPt = rowPos.getCentre();
        REQUIRE (list.getRowContainingPosition (clickPt.x, clickPt.y) == finalRow);
        auto* listModel = list.getListBoxModel();
        REQUIRE (listModel != nullptr);
        const auto fakeSource = juce::Desktop::getInstance().getMainMouseSource();
        const juce::MouseEvent click (fakeSource, clickPt.toFloat(), juce::ModifierKeys::leftButtonModifier,
                                      0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &list, &list, juce::Time::getCurrentTime(),
                                      clickPt.toFloat(), juce::Time::getCurrentTime(), 1, false);
        listModel->listBoxItemClicked (finalRow, click);
        // Second click after dismissal guard must be ignored.
        listModel->listBoxItemClicked (finalRow, click);

        CHECK (callbackCount == 1);
        REQUIRE (project.mixer[1].effects.size() == 1);
        CHECK (juce::String (project.mixer[1].effects[0].pluginPath) == launched.picker->itemAt (finalRow)->plugin.path);
    }

    // 2. End + Enter from list (in both docked and floating strip host sizes) -> selection stays separate from activation.
    for (const auto [w, h] : { std::pair { 1280, 720 }, std::pair { 232, 360 } })
    {
        int callbackCount = 0;
        EffectPicker::Choice chosen;
        LaunchedPicker launched (w, h, { 10, h - 80, std::min (212, w - 20), 22 },
                                 [&] (EffectPicker::Choice c)
                                 {
                                     ++callbackCount;
                                     chosen = c;
                                 },
                                 &catalog, &policy);

        auto& list = launched.picker->resultsList();
        auto& search = launched.picker->searchEditor();
        auto& fileBtn = launched.picker->pluginFileButton();
        REQUIRE (launched.picker->selectedRow() == 0);

        // Arrow / Page / Home / End navigation via KeyListener must move selection & scroll, NEVER insert!
        CHECK (launched.picker->handleKey (juce::KeyPress (juce::KeyPress::downKey), &search));
        CHECK (launched.picker->selectedRow() == 1);
        CHECK (launched.picker->handleKey (juce::KeyPress (juce::KeyPress::pageDownKey), &search));
        CHECK (launched.picker->selectedRow() > 1);
        CHECK (launched.picker->handleKey (juce::KeyPress (juce::KeyPress::homeKey), &list));
        CHECK (launched.picker->selectedRow() == 0);
        CHECK (launched.picker->handleKey (juce::KeyPress (juce::KeyPress::endKey), &list));
        CHECK (launched.picker->selectedRow() == finalRow);
        CHECK (list.getLocalBounds().intersects (list.getRowPosition (finalRow, true)));

        // Tab cycles cleanly through search -> list -> fileButton -> search without inserting.
        CHECK (launched.picker->handleKey (juce::KeyPress (juce::KeyPress::tabKey), &search));
        CHECK (launched.picker->handleKey (juce::KeyPress (juce::KeyPress::tabKey), &list));
        CHECK (launched.picker->handleKey (juce::KeyPress (juce::KeyPress::tabKey), &fileBtn));
        CHECK (callbackCount == 0);

        // Enter on list activates the selected final row exactly once.
        CHECK (launched.picker->handleKey (juce::KeyPress (juce::KeyPress::returnKey), &list));
        CHECK (launched.picker->handleKey (juce::KeyPress (juce::KeyPress::returnKey), &list));
        CHECK (callbackCount == 1);
        CHECK (chosen.pluginPath == launched.picker->itemAt (finalRow)->plugin.path);
    }

    // 3. Default asynchronous callback contract: activation does NOT invoke synchronously inside activateSelection().
    {
        int syncCalls = 0;
        LaunchedPicker launched (1280, 720, { 480, 640, 88, 20 },
                                 [&] (EffectPicker::Choice) { ++syncCalls; },
                                 &catalog, &policy, true /* asyncCallback */);
        REQUIRE (launched.picker->activateSelection());
        CHECK (syncCalls == 0);   // deferred asynchronously via MessageManager::callAsync
    }
}

TEST_CASE ("EffectPicker filter transitions, zero-match safety, file button, Escape, and host close",
           "[effectPicker][filtering]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto catalog = makeCatalogWithEffects (60);
    engine::PluginPolicy policy;
    const int builtInCount = static_cast<int> (dsp::allEffectTypes.size());

    // 1. Scroll to bottom -> filter to 1 match -> clear -> search nonexistent -> Enter does nothing -> file button works.
    {
        int calls = 0;
        EffectPicker::Choice lastChoice;
        LaunchedPicker launched (1280, 720, { 480, 640, 88, 20 },
                                 [&] (EffectPicker::Choice c)
                                 {
                                     ++calls;
                                     lastChoice = c;
                                 },
                                 &catalog, &policy);

        const int bottomRow = builtInCount + 59;
        launched.picker->scrollToRow (bottomRow);
        launched.picker->resultsList().selectRow (bottomRow);

        // Filter down to a single match.
        launched.picker->setQuery ("ThirdParty FX 0007");
        REQUIRE (launched.picker->resultCount() == 1);
        CHECK (launched.picker->selectedRow() == 0);
        CHECK (launched.picker->hoveredRow() == -1);
        CHECK (launched.picker->resultsList().getViewport()->getViewPositionY() == 0);
        CHECK (launched.picker->resultsList().getLocalBounds().intersects (launched.picker->resultsList().getRowPosition (0, true)));

        // Clear query -> full list restored, stable selection on ThirdParty FX 0007 remains visible!
        launched.picker->setQuery ({});
        REQUIRE (launched.picker->resultCount() == builtInCount + 60);
        REQUIRE (launched.picker->selectedRow() == builtInCount + 6);
        CHECK (launched.picker->resultsList().getLocalBounds().intersects (
            launched.picker->resultsList().getRowPosition (launched.picker->selectedRow(), true)));

        // Search nonexistent -> 0 matches, Enter does NOTHING (no accidental file dialog!).
        launched.picker->setQuery ("zzzz_does_not_exist_999");
        CHECK (launched.picker->resultCount() == 0);
        CHECK (launched.picker->selectedRow() == -1);
        CHECK_FALSE (launched.picker->activateSelection());
        CHECK (calls == 0);

        // Explicit activation of Plugin file... button works independently.
        REQUIRE (launched.picker->activateFileButton());
        CHECK_FALSE (launched.picker->activateFileButton());   // once only
        CHECK (calls == 1);
        CHECK (lastChoice.browse());
    }

    // 2. Escape dismisses with zero callbacks.
    {
        int calls = 0;
        LaunchedPicker launched (1280, 720, { 480, 640, 88, 20 },
                                 [&] (EffectPicker::Choice) { ++calls; },
                                 &catalog, &policy);
        launched.picker->dismissWithoutPicking();
        CHECK_FALSE (launched.picker->activateSelection());
        CHECK_FALSE (launched.picker->activateFileButton());
        CHECK (calls == 0);
    }

    // 3. Closing/deleting host window while popup is open dismisses safely with zero callbacks.
    {
        int calls = 0;
        auto host = std::make_unique<juce::Component>();
        host->setSize (1280, 720);
        auto picker = std::make_unique<EffectPicker> ([&] (EffectPicker::Choice) { ++calls; }, &catalog, &policy);
        picker->setInvokeAsync (false);
        picker->attachHost (host.get(), nullptr, { 480, 640, 88, 20 });
        host.reset();   // triggers componentBeingDeleted
        CHECK_FALSE (picker->activateSelection());
        CHECK (calls == 0);
    }
}

TEST_CASE ("EffectPicker geometry stays bounded across 720p/1080p/4K, scaling factors, all edges, duplicate names, long names, and rapid reopen",
           "[effectPicker][geometry]")
{
    const juce::ScopedJuceInitialiser_GUI juce;

    // 1. Resolution x DPI scaling matrix (logical viewport sizes for 1280x720, 1920x1080, 3840x2160 at 100%, 125%, 150%, 200%).
    struct ViewportCase { int w; int h; };
    const std::vector<ViewportCase> viewports {
        { 1280, 720 }, { 1024, 576 }, { 853, 480 }, { 640, 360 },
        { 1920, 1080 }, { 1536, 864 }, { 960, 540 },
        { 3840, 2160 }, { 3072, 1728 }, { 2560, 1440 },
        { 232, 360 }, { 232, 260 }
    };

    for (const auto& vp : viewports)
    {
        const juce::Rectangle<int> host (0, 0, vp.w, vp.h);
        const std::vector<juce::Rectangle<int>> anchors {
            { 8, 8, 80, 20 },                                              // top-left edge
            { std::max (0, vp.w - 88), 8, 80, 20 },                        // top-right edge
            { 8, std::max (0, vp.h - 28), 80, 20 },                        // bottom-left edge
            { std::max (0, vp.w - 88), std::max (0, vp.h - 28), 80, 20 },  // bottom-right edge
            { vp.w / 2 - 40, vp.h / 2 - 10, 80, 20 }                       // center
        };

        for (const auto& anchor : anchors)
        {
            for (const int count : { 0, 1, 10, 100 })
            {
                const auto layout = EffectPicker::computePopupLayout (host, anchor, count);
                CHECK (layout.contentWidth > 0);
                CHECK (layout.contentHeight > 0);
                CHECK (layout.contentWidth + 40 <= vp.w + 40);
                CHECK (layout.contentHeight + 40 <= vp.h + 40);
                if (! layout.compact)
                {
                    const int maxCap = std::min (EffectPicker::normalMaxHeight, static_cast<int> (std::floor (vp.h * 0.70)));
                    CHECK (layout.contentHeight <= maxCap);
                }
            }
        }
    }

    // 2. Duplicate display names + ultra-long plugin names preserve exact stable identity & clamped width.
    {
        engine::PluginCatalog cat;
        engine::PluginEntry a = makeEffectEntry (1, "Vintage Comp ", "VST3", "VendorA");
        a.name = "Vintage Comp";
        engine::PluginEntry b = makeEffectEntry (2, "Vintage Comp ", "CLAP", "VendorB");
        b.name = "Vintage Comp";
        engine::PluginEntry longName = makeEffectEntry (3, "Long ", "VST3", "ExtremelyLongManufacturerNameAudioCorp");
        longName.name = "Ultra Super Long Mastering Multiband Dynamic Saturation Equalizer Pro Mk IV Extended Studio Edition";
        cat.put (a);
        cat.put (b);
        cat.put (longName);

        EffectPicker::Choice chosen;
        LaunchedPicker launched (1280, 720, { 480, 640, 88, 20 },
                                 [&] (EffectPicker::Choice c) { chosen = c; },
                                 &cat, nullptr);
        launched.picker->setQuery ("Vintage Comp");
        REQUIRE (launched.picker->resultCount() == 2);
        CHECK (launched.picker->itemAt (0)->stableKey != launched.picker->itemAt (1)->stableKey);
        launched.picker->resultsList().selectRow (1);
        REQUIRE (launched.picker->activateSelection());
        CHECK (chosen.pluginPath == launched.picker->itemAt (1)->plugin.path);
        CHECK (launched.picker->getWidth() <= EffectPicker::preferredWidth);
    }

    // 3. Rapid reopen cycles leave zero stale state or crashes.
    {
        const auto cat = makeCatalogWithEffects (15);
        int calls = 0;
        for (int i = 0; i < 10; ++i)
        {
            LaunchedPicker launched (1280, 720, { 480, 640, 88, 20 },
                                     [&] (EffectPicker::Choice) { ++calls; },
                                     &cat, nullptr);
            launched.picker->dismissWithoutPicking();
        }
        CHECK (calls == 0);
    }
}

TEST_CASE ("EffectPicker omits retired built-in Mr. Vocal Studio while preserving external VST3 with the same name",
           "[effectPicker][retired]")
{
    const juce::ScopedJuceInitialiser_GUI juce;

    // Built-in search must never include retired Mr. Vocal Studio, while other vocal effects stay present.
    const auto builtInVocal = EffectPicker::matching ("vocal");
    bool sawPitchTune = false;
    bool sawVocalRider = false;
    for (const auto t : builtInVocal)
    {
        CHECK (std::string (dsp::toString (t)) != "mrVocalStudio");
        CHECK (std::string (dsp::displayName (t)) != "Mr. Vocal Studio");
        if (t == dsp::EffectType::mrAutoPitch) sawPitchTune = true;
        if (t == dsp::EffectType::mrVocalRider) sawVocalRider = true;
    }
    CHECK (sawPitchTune);
    CHECK (sawVocalRider);
    CHECK (EffectPicker::matching ("Mr. Vocal Studio").empty());
    CHECK (EffectPicker::matching ("mrVocalStudio").empty());

    // An installed external VST3 named "Mr. Vocal Studio" MUST remain 100% discoverable and selectable.
    engine::PluginCatalog cat;
    engine::PluginEntry ext;
    ext.path = "/mock/vst3/Mr. Vocal Studio.vst3";
    ext.name = "Mr. Vocal Studio";
    ext.vendor = "Danyel OZ";
    ext.format = "VST3";
    ext.stableId = "vst3:com.danyeloz.mrvocalstudio";
    ext.isInstrument = false;
    ext.outcome = engine::ProbeOutcome::ok;
    ext.presentOnDisk = true;
    cat.put (ext);

    engine::PluginPolicy policy;
    EffectPicker::Choice chosen;
    LaunchedPicker launched (1280, 720, { 480, 640, 88, 20 },
                             [&] (EffectPicker::Choice c) { chosen = c; },
                             &cat, &policy);
    launched.picker->setQuery ("Mr. Vocal Studio");
    REQUIRE (launched.picker->resultCount() == 1);
    const auto* item = launched.picker->itemAt (0);
    REQUIRE (item != nullptr);
    CHECK_FALSE (item->builtIn.has_value());
    CHECK (item->plugin.name == "Mr. Vocal Studio");
    CHECK (item->plugin.format == "VST3");
    REQUIRE (launched.picker->activateSelection());
    CHECK_FALSE (chosen.builtIn.has_value());
    CHECK (chosen.pluginPath == ext.path);
}
