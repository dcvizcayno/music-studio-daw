#include <DrummerFile.h>
#include <Studio.h>
#include <ui/LookAndFeel.h>
#include <views/InstrumentBrand.h>
#include <views/InstrumentPicker.h>
#include <views/MrDrummerView.h>

#include <ms/engine/SoundFonts.h>
#include <ms/model/PadDrummer.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>

using namespace ms;
using namespace ms::app;
namespace dr = ms::model::drummer;

namespace
{
    struct ScopedJuceGui
    {
        juce::ScopedJuceInitialiser_GUI gui;
        ms::ui::StudioLookAndFeel laf;
        ScopedJuceGui()
        {
           #ifdef MS_TEST_SOUNDFONT
            engine::setDefaultSoundFont (MS_TEST_SOUNDFONT);
           #endif
            juce::LookAndFeel::setDefaultLookAndFeel (&laf);
        }
        ~ScopedJuceGui() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }
    };

    struct Rig
    {
        ScopedJuceGui gui;
        Studio studio;
        model::Id id = instrumentpicker::addFromSpec (studio, "drummer:studio");
        MrDrummerView view { studio, id };
        dr::Kit& kit() { return *studio.project().findInstrument (id)->drummer; }
    };

    template <typename T>
    T* child (juce::Component& parent, const juce::String& title)
    {
        for (auto* c : parent.getChildren())
        {
            if (auto* t = dynamic_cast<T*> (c); t != nullptr && c->getTitle() == title)
                return t;
            if (auto* deeper = child<T> (*c, title))
                return deeper;
        }
        return nullptr;
    }

    juce::MouseEvent clickAt (juce::Component& c, juce::Point<int> p, juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
    {
        const auto now = juce::Time::getCurrentTime();
        return { juce::Desktop::getInstance().getMainMouseSource(), p.toFloat(), mods, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, p.toFloat(), now, 1, false };
    }
}

TEST_CASE ("Mr Drummer is in the instrument picker with every starter kit", "[drummer][view]")
{
    ScopedJuceGui gui;
    Studio studio;
    juce::PopupMenu menu;
    instrumentpicker::addItems (menu, studio, 100, true);
    std::set<int> ids;
    std::function<void (const juce::PopupMenu&)> walk = [&] (const juce::PopupMenu& m)
    {
        for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
        {
            auto& item = it.getItem();
            if (item.subMenu != nullptr)
                walk (*item.subMenu);
            else if (item.itemID != 0)
                CHECK (ids.insert (item.itemID).second);   // no two items share an id
        }
    };
    walk (menu);
    std::set<juce::String> kits;
    for (const auto menuId : ids)
        if (const auto spec = instrumentpicker::specFor (menuId, studio, 100, true); spec.startsWith ("drummer:"))
            kits.insert (spec);
    CHECK (kits.size() == dr::kitPresets().size());

    const auto probe = instrumentpicker::probe ("drummer:jazz");
    REQUIRE (probe.has_value());
    CHECK (probe->kind == model::InstrumentKind::drummer);
    const auto id = instrumentpicker::addFromSpec (studio, "drummer:jazz");
    REQUIRE (id != model::invalidId);
    CHECK (studio.project().findInstrument (id)->drummer->preset == "jazz");
    CHECK (juce::String (instrumentBrand::forSound ("drummer:jazz", true)) == "Mr Drummer");
}

TEST_CASE ("Mr Drummer: kits change the sounds, keep the pad notes and undo in one step", "[drummer][view]")
{
    Rig rig;
    rig.view.setLayout ("chromatic");
    const auto notes = dr::notesOf (rig.kit());
    CHECK (notes == dr::layoutNotes ("chromatic"));
    const auto before = rig.kit();
    rig.view.loadStarterKit ("eight");
    CHECK (rig.kit().preset == "eight");
    CHECK (dr::notesOf (rig.kit()) == notes);
    REQUIRE (rig.studio.undo());
    CHECK (rig.kit() == before);
}

TEST_CASE ("Mr Drummer: tapping a controller's pads in order teaches the notes", "[drummer][view]")
{
    Rig rig;
    const auto before = dr::notesOf (rig.kit());
    rig.view.startLearn (0, 8);
    CHECK (rig.view.isLearning());
    for (const int n : { 48, 49, 49, 50, 51, 44, 45, 46, 47 })   // one pad tapped twice
        rig.view.controllerNote (n);
    CHECK_FALSE (rig.view.isLearning());
    const auto after = dr::notesOf (rig.kit());
    CHECK (std::vector<int> (after.begin(), after.begin() + 8) == std::vector<int> { 48, 49, 50, 51, 44, 45, 46, 47 });
    CHECK (std::set<int> (after.begin(), after.end()).size() == after.size());
    REQUIRE (rig.studio.undo());
    CHECK (dr::notesOf (rig.kit()) == before);

    // Stopping early keeps what was tapped; dropping it changes nothing.
    rig.view.startLearn (0, 16);
    rig.view.controllerNote (100);
    rig.view.finishLearn (true);
    CHECK (rig.kit().pads[0].note == 100);
    rig.view.startLearn (1, 1);
    rig.view.finishLearn (false);
    CHECK (rig.kit().pads[1].note == before[1]);

    // A note no pad uses is explained.
    rig.view.controllerNote (127);
    CHECK (rig.view.statusText().contains ("no pad uses"));
}

TEST_CASE ("Mr Drummer: beats go to the selected pattern as one undo step", "[drummer][view]")
{
    Rig rig;
    const auto pattern = rig.studio.project().addPattern ("Verse");
    rig.studio.selectPattern (pattern);
    rig.view.writeBeat (dr::beats().front().id);
    CHECK_FALSE (rig.studio.project().findPattern (pattern)->notes[rig.id].empty());
    REQUIRE (rig.studio.undo());
    REQUIRE (rig.studio.project().findPattern (pattern) != nullptr);
    CHECK (rig.studio.project().findPattern (pattern)->notes[rig.id].empty());

    juce::MidiMessageSequence drums;
    for (int beat = 0; beat < 8; ++beat)
    {
        drums.addEvent (juce::MidiMessage::noteOn (10, beat % 2 == 0 ? 36 : 38, juce::uint8 (90)), beat * 480.0);
        drums.addEvent (juce::MidiMessage::noteOff (10, beat % 2 == 0 ? 36 : 38), beat * 480.0 + 120.0);
    }
    drums.addEvent (juce::MidiMessage::noteOn (1, 60, juce::uint8 (90)), 0.0);   // a melody: left out
    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (480);
    midi.addTrack (drums);
    const auto file = juce::File::createTempFile (".mid");
    {
        juce::FileOutputStream out (file);
        REQUIRE (midi.writeTo (out));
    }
    juce::String error;
    const auto beat = MrDrummerView::readMidiBeat (file, error);
    REQUIRE (beat.has_value());
    CHECK (beat->hits.size() == 8);
    CHECK (beat->steps == 32);
    rig.view.writeMidiBeat (file);
    const auto& written = rig.studio.project().findPattern (rig.studio.selectedPattern())->notes[rig.id];
    REQUIRE (written.size() >= 8);
    CHECK (dr::padForNote (rig.kit(), written.front().key) == dr::padForPart (rig.kit(), "kick"));
    (void) file.deleteFile();
}

TEST_CASE ("Mr Drummer: clicking pads and turning a dial", "[drummer][view]")
{
    Rig rig;
    auto* pads = child<juce::Component> (rig.view, "Pads");
    REQUIRE (pads != nullptr);
    // Pad 1 is at the bottom left; pad 16 at the top right.
    pads->mouseDown (clickAt (*pads, { 10, pads->getHeight() - 10 }));
    pads->mouseUp (clickAt (*pads, { 10, pads->getHeight() - 10 }));
    CHECK (rig.view.selectedPad() == 0);
    pads->mouseDown (clickAt (*pads, { pads->getWidth() - 10, 10 }));
    CHECK (rig.view.selectedPad() == 15);
    // A right-click plays without picking.
    pads->mouseDown (clickAt (*pads, { 10, pads->getHeight() - 10 }, juce::ModifierKeys::rightButtonModifier));
    CHECK (rig.view.selectedPad() == 15);
    rig.view.setBank (1);
    CHECK (rig.view.selectedPad() == 31);

    rig.view.selectPad (2);
    auto* volume = child<juce::Slider> (rig.view, "Pad volume");
    REQUIRE (volume != nullptr);
    const auto before = rig.kit().pads[2].volume;
    volume->onDragStart();
    volume->setValue (0.3, juce::sendNotificationSync);
    volume->setValue (0.2, juce::sendNotificationSync);
    volume->onDragEnd();
    CHECK (std::abs (rig.kit().pads[2].volume - 0.2f) < 1.0e-6f);
    REQUIRE (rig.studio.undo());   // the whole drag is one step
    CHECK (std::abs (rig.kit().pads[2].volume - before) < 1.0e-6f);
}

TEST_CASE ("Mr Drummer: a drum moved to another pad takes its beat along", "[drummer][view]")
{
    Rig rig;
    rig.view.setLayout ("chromatic");
    rig.view.writeBeat (dr::beats().front().id);
    const auto kicks = [&]
    {
        const auto kick = rig.kit().pads[static_cast<size_t> (dr::padForPart (rig.kit(), "kick"))].note;
        const auto& notes = rig.studio.project().findPattern (rig.studio.selectedPattern())->notes[rig.id];
        return std::count_if (notes.begin(), notes.end(), [&] (const auto& n) { return n.key == kick; });
    };
    const auto expected = kicks();
    REQUIRE (expected > 0);

    // Dragging pad 2 (the kick) onto pad 1.
    auto* pads = child<juce::Component> (rig.view, "Pads");
    REQUIRE (pads != nullptr);
    const juce::Point<int> one { pads->getWidth() / 8, pads->getHeight() - 20 }, two { pads->getWidth() * 3 / 8, pads->getHeight() - 20 };
    const auto dragTo = [&] (juce::Point<int> p)
    {
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent { juce::Desktop::getInstance().getMainMouseSource(), p.toFloat(), juce::ModifierKeys::leftButtonModifier, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f,
                                  pads, pads, now, two.toFloat(), now, 1, true };
    };
    const auto before = rig.kit();
    pads->mouseDown (clickAt (*pads, two));
    pads->mouseDrag (dragTo (one));
    pads->mouseUp (dragTo (one));
    CHECK (rig.kit().pads[0].part == "kick");
    CHECK (rig.kit().pads[1].part == "sideStick");
    CHECK (rig.view.selectedPad() == 0);
    CHECK (dr::notesOf (rig.kit()) == dr::notesOf (before));
    CHECK (kicks() == expected);
    REQUIRE (rig.studio.undo());
    CHECK (rig.kit() == before);
    CHECK (kicks() == expected);

    // A click that hardly moves swaps nothing.
    pads->mouseDown (clickAt (*pads, two));
    pads->mouseDrag (dragTo (two + juce::Point<int> (3, 0)));
    pads->mouseUp (dragTo (two + juce::Point<int> (3, 0)));
    CHECK (rig.kit() == before);

    // Picking a drum under Pad sound that another pad has: the two trade places, in one undo step.
    rig.view.selectPad (0);
    rig.view.loadPadSound ("room", 1);
    CHECK (rig.kit().pads[0].name == "Kick Drum");
    CHECK (rig.kit().pads[0].layers == dr::makeKit ("room").pads[1].layers);
    CHECK (rig.kit().pads[1].part == "sideStick");
    CHECK (kicks() == expected);
    REQUIRE (rig.studio.undo());
    CHECK (rig.kit() == before);

    // A copy leaves the first one and the written notes alone.
    rig.view.selectPad (15);
    rig.view.copyPadSound (1);
    CHECK (rig.kit().pads[15].part == "kick");
    CHECK (rig.kit().pads[15].note == before.pads[15].note);
    CHECK (rig.kit().pads[1] == before.pads[1]);
    CHECK (kicks() == expected);
}

TEST_CASE ("Mr Drummer: samples and kit files load, and a deleted instrument is harmless", "[drummer][view]")
{
    Rig rig;
    const auto folder = juce::File::createTempFile ("samples");
    REQUIRE (folder.createDirectory());
    juce::Array<juce::File> files;
    for (const char* name : { "One.wav", "Two.wav" })
    {
        const auto f = folder.getChildFile (name);
        juce::AudioBuffer<float> b (1, 4800);
        for (int i = 0; i < b.getNumSamples(); ++i)
            b.setSample (0, i, std::sin (static_cast<float> (i) * 0.1f) * 0.5f);
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> out (f.createOutputStream());
        auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions {}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (16));
        REQUIRE (writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples()));
        files.add (f);
    }
    files.add (folder.getChildFile ("notes.txt"));
    rig.view.addSamplesTo (4, files, false);
    CHECK (rig.view.selectedPad() == 4);
    REQUIRE (rig.kit().pads[4].layers.size() == 2);
    CHECK (rig.kit().pads[4].name == "One");
    CHECK (dr::layersAt (rig.kit().pads[4], 64).size() == 1);

    const auto kitFile = folder.getChildFile ("Mine.msdrumkit");
    rig.view.saveKitFile (kitFile);
    REQUIRE (kitFile.existsAsFile());
    rig.view.loadStarterKit ("jazz");
    rig.view.loadKitFile (kitFile);
    CHECK (rig.kit().pads[4].layers.size() == 2);
    CHECK (rig.kit().name == "Mine");

    rig.studio.checkpoint();
    rig.studio.project().removeInstrument (rig.id);
    rig.studio.changed();
    rig.view.selectPad (3);
    rig.view.loadStarterKit ("jazz");
    rig.view.writeBeat (dr::beats().front().id);
    rig.view.controllerNote (36);
    (void) rig.view.createComponentSnapshot (rig.view.getLocalBounds());
    (void) folder.deleteRecursively();
}

TEST_CASE ("Mr Drummer: no control overlaps another or leaves the window", "[drummer][view]")
{
    Rig rig;
    for (const auto size : { juce::Point<int> (MrDrummerView::defaultWidth, MrDrummerView::defaultHeight),
                             juce::Point<int> (MrDrummerView::minWidth, MrDrummerView::minHeight), juce::Point<int> (1900, 1100) })
    {
        rig.view.setSize (size.x, size.y);
        const auto& children = rig.view.getChildren();
        for (int i = 0; i < children.size(); ++i)
        {
            auto* a = children[i];
            if (! a->isVisible())
                continue;
            INFO (size.x << " wide, " << a->getTitle() << " / " << a->getName() << " " << a->getBounds().toString());
            CHECK (rig.view.getLocalBounds().contains (a->getBounds()));
            CHECK (a->getWidth() >= 24);
            CHECK (a->getHeight() >= 20);
            for (int j = i + 1; j < children.size(); ++j)
                if (children[j]->isVisible())
                    CHECK_FALSE (a->getBounds().intersects (children[j]->getBounds()));
        }
    }
    // For a look by eye: MS_DRUMMER_SHOTS=<folder>.
    if (const auto shots = juce::SystemStats::getEnvironmentVariable ("MS_DRUMMER_SHOTS", {}); shots.isNotEmpty())
        for (const auto& look : ui::factoryLooks())
        {
            ui::applyLook (look.id);
            rig.gui.laf.applyTokens();
            for (const bool compact : { false, true })
            {
                rig.view.setSize (compact ? MrDrummerView::minWidth : MrDrummerView::defaultWidth, compact ? MrDrummerView::minHeight : MrDrummerView::defaultHeight);
                rig.view.sendLookAndFeelChange();
                const auto file = juce::File (shots).getChildFile (look.id + (compact ? "-small" : "") + ".png");
                (void) file.deleteFile();
                juce::FileOutputStream out (file);
                juce::PNGImageFormat().writeImageToStream (rig.view.createComponentSnapshot (rig.view.getLocalBounds(), true, 2.0f), out);
            }
        }
}

#if JUCE_LINUX
TEST_CASE ("Mr Drummer: its window opens once per instrument and closes with it", "[drummer][window]")
{
    if (juce::SystemStats::getEnvironmentVariable ("DISPLAY", {}).isEmpty())
        SKIP ("no display");
    ScopedJuceGui gui;
    Studio studio;
    const auto id = instrumentpicker::addFromSpec (studio, "drummer:studio");
    const auto other = instrumentpicker::addFromSpec (studio, "sound:0:0");
    const auto windows = []
    {
        int n = 0;
        for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
            n += dynamic_cast<juce::DocumentWindow*> (juce::TopLevelWindow::getTopLevelWindow (i)) != nullptr ? 1 : 0;
        return n;
    };
    studio.selectInstrument (other);
    drummerWindow::open (studio, id);
    CHECK (windows() == 1);
    CHECK (studio.selectedInstrument() == id);   // so a controller plays it at once
    CHECK (juce::Component::getNumCurrentlyModalComponents() == 0);
    drummerWindow::open (studio, id);
    CHECK (windows() == 1);
    studio.project().removeInstrument (id);
    studio.changed();
    juce::Timer::callAfterDelay (100, [] { juce::MessageManager::getInstance()->stopDispatchLoop(); });
    juce::MessageManager::getInstance()->runDispatchLoop();
    CHECK (windows() == 0);
    drummerWindow::open (studio, id);
    CHECK (windows() == 0);
    drummerWindow::closeAll();
}
#endif
