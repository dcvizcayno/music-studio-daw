// Guitar dock regression suite (ADR-0201, QA G01-G03).
// G01/G02: a mouse wheel anywhere over the Guitar dock must never start, stop or seek the song
// transport and must never audition a note. A wheel-button (middle) press must not audition
// either; that was the proven path from "using the wheel" to a sounding note.
// G03: Small / Medium / Large neck geometry, shared by drawing and hit-testing.
#include <Studio.h>
#include <ui/LookAndFeel.h>
#include <views/FretboardView.h>
#include <views/RhythmStarterView.h>

#include <ms/model/Fretboard.h>
#include <ms/model/Project.h>

#include <catch2/catch_test_macros.hpp>

#include <memory>

using namespace ms;
using namespace ms::app;
namespace fb = ms::model::fretboard;

namespace
{
    struct ScopedJuceGui
    {
        juce::ScopedJuceInitialiser_GUI gui;
        ms::ui::StudioLookAndFeel laf;
        ScopedJuceGui()  { juce::LookAndFeel::setDefaultLookAndFeel (&laf); }
        ~ScopedJuceGui() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }
    };

    /** Puts the view in a real desktop window on Windows so wheel events travel through
        ComponentPeer::handleMouseWheel exactly like WM_MOUSEWHEEL; elsewhere dispatches to the
        component under the point. */
    struct Host : juce::Component
    {
        FretboardView& view;
        juce::TextEditor focusElsewhere;
        bool nativePeer = false;
        juce::int64 t = juce::Time::currentTimeMillis() + 1000;

        Host (FretboardView& v, int w, int h) : view (v)
        {
            addAndMakeVisible (focusElsewhere);
            addAndMakeVisible (view);
            setSize (w, h + 24);
            focusElsewhere.setBounds (0, 0, w, 24);
            view.setBounds (0, 24, w, h);
            setVisible (true);
           #if JUCE_WINDOWS
            setAlwaysOnTop (true);
            addToDesktop (juce::ComponentPeer::windowIsTemporary);
            nativePeer = getPeer() != nullptr;
           #endif
            focusElsewhere.grabKeyboardFocus();
        }

        ~Host() override
        {
            if (isOnDesktop())
                removeFromDesktop();
        }

        void wheelAt (juce::Point<int> viewPt, float dy, juce::ModifierKeys mods, bool smooth, bool inertial)
        {
            juce::MouseWheelDetails w {};
            w.deltaY = dy;
            w.isSmooth = smooth;
            w.isInertial = inertial;
            t += 40;
            juce::ModifierKeys::currentModifiers = mods;
            if (nativePeer)
                if (auto* peer = getPeer())
                {
                    peer->handleMouseWheel (juce::MouseInputSource::InputSourceType::mouse,
                                            juce::Point<float> ((float) viewPt.x, (float) (viewPt.y + 24)), t, w);
                    juce::ModifierKeys::currentModifiers = {};
                    return;
                }
            if (auto* hit = view.getComponentAt (viewPt))
            {
                const auto local = hit->getLocalPoint (&view, viewPt).toFloat();
                const juce::MouseEvent ev (juce::Desktop::getInstance().getMainMouseSource(), local, mods,
                                           0.0f, 0.0f, 0.0f, 0.0f, 0.0f, hit, hit, juce::Time (t), local, juce::Time (t), 0, false);
                hit->mouseWheelMove (ev, w);
            }
            juce::ModifierKeys::currentModifiers = {};
        }
    };

    juce::MouseEvent pressOn (juce::Component& c, juce::Point<float> p, juce::ModifierKeys mods)
    {
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, mods,
                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, p, now, 1, false);
    }

    void addGuitar (Studio& studio)
    {
        const auto id = studio.project().addInstrument ("Acoustic Steel", model::InstrumentKind::plucked);
        studio.changed();
        studio.selectInstrument (id);
    }
}

TEST_CASE ("G01/G02 Wheel over every part of the Guitar dock never touches transport or audition", "[guitar][wheel][G01][G02]")
{
    ScopedJuceGui gui;
    Studio studio;
    addGuitar (studio);
    FretboardView view (studio);
    Host host (view, 1280, 420);

    const auto playheadBefore = studio.playhead();
    const auto previewsBefore = view.previewEventCount();
    const auto sizeBefore = view.neckSize();
    REQUIRE_FALSE (studio.isPlaying());

    int events = 0;
    for (const bool playing : { false, true })
    {
        if (playing)
        {
            studio.togglePlay();   // the "playing" pass: the wheel must not stop or seek either
        }
        const auto wasPlaying = studio.isPlaying();
        const auto beatBefore = studio.playhead();
        for (int y = 2; y < 420; y += 13)
            for (int x = 2; x < 1280; x += 37)
                for (const auto mods : { juce::ModifierKeys(), juce::ModifierKeys (juce::ModifierKeys::shiftModifier),
                                         juce::ModifierKeys (juce::ModifierKeys::ctrlModifier) })
                {
                    host.wheelAt ({ x, y }, (x + y) % 2 == 0 ? 0.35f : -0.35f, mods, (x % 3) == 0, (y % 5) == 0);
                    ++events;
                }
        CHECK (studio.isPlaying() == wasPlaying);
        if (! playing)
            CHECK (studio.playhead() == beatBefore);
    }
    if (studio.isPlaying())
        studio.togglePlay();

    INFO ("wheel events dispatched: " << events);
    CHECK (events > 3000);
    CHECK (view.previewEventCount() == previewsBefore);   // no audition note-on or note-off
    CHECK (view.neckSize() == sizeBefore);                // combos ignore an unfocused wheel
    (void) playheadBefore;
}

TEST_CASE ("G02 Only a primary press auditions a fret; wheel-button and right presses do not", "[guitar][wheel][G02]")
{
    ScopedJuceGui gui;
    Studio studio;
    addGuitar (studio);
    FretboardView view (studio);
    view.setSize (1280, 420);
    auto* neck = view.neckComponent();
    REQUIRE (neck != nullptr);
    REQUIRE (neck->getHeight() > 60);

    const juce::Point<float> fret5 { neck->getWidth() * 0.35f, neck->getHeight() * 0.35f };

    // Wheel button (middle) press and drag: silent.
    const auto before = view.previewEventCount();
    neck->mouseDown (pressOn (*neck, fret5, juce::ModifierKeys (juce::ModifierKeys::middleButtonModifier)));
    neck->mouseDrag (pressOn (*neck, fret5.translated (0, 20), juce::ModifierKeys (juce::ModifierKeys::middleButtonModifier)));
    neck->mouseUp (pressOn (*neck, fret5, {}));
    CHECK (view.previewEventCount() == before);
    CHECK_FALSE (studio.isPlaying());

    // Right press toggles a grip and stays silent.
    neck->mouseDown (pressOn (*neck, fret5, juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier)));
    neck->mouseUp (pressOn (*neck, fret5, {}));
    CHECK (view.previewEventCount() == before);

    // Deliberate left click still auditions, and release stops the note (no stuck note).
    neck->mouseDown (pressOn (*neck, fret5, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier)));
    CHECK (view.previewEventCount() == before + 1);
    neck->mouseUp (pressOn (*neck, fret5, {}));
    CHECK (view.previewEventCount() == before + 2);
    CHECK_FALSE (studio.isPlaying());

    // Write mode must not write a note from a middle press.
    const auto patternId = studio.selectedPattern();
    const auto countNotes = [&]
    {
        const auto* p = studio.project().findPattern (patternId);
        size_t n = 0;
        if (p != nullptr)
            for (const auto& [id, list] : p->notes)
                n += list.size();
        return n;
    };
    const auto notesBefore = countNotes();
    neck->mouseDown (pressOn (*neck, fret5, juce::ModifierKeys (juce::ModifierKeys::middleButtonModifier)));
    neck->mouseUp (pressOn (*neck, fret5, {}));
    CHECK (countNotes() == notesBefore);
}

TEST_CASE ("G03 Neck sizes: compact default, monotonic, shared geometry, persisted ids", "[guitar][G03]")
{
    STATIC_REQUIRE (fb::neckHeight (fb::NeckSize::medium, 6) == 90.0f);
    STATIC_REQUIRE (fb::neckHeight (fb::NeckSize::small, 6) < fb::neckHeight (fb::NeckSize::medium, 6));
    STATIC_REQUIRE (fb::neckHeight (fb::NeckSize::medium, 6) < fb::neckHeight (fb::NeckSize::large, 6));
    STATIC_REQUIRE (fb::neckHeight (fb::NeckSize::small, 4) >= 48.0f);   // ukulele / 4-string bass stays legible
    CHECK (fb::neckSizeFromId (fb::neckSizeId (fb::NeckSize::small)) == fb::NeckSize::small);
    CHECK (fb::neckSizeFromId (fb::neckSizeId (fb::NeckSize::large)) == fb::NeckSize::large);
    CHECK (fb::neckSizeFromId ("garbage") == fb::NeckSize::medium);

    ScopedJuceGui gui;
    Studio studio;
    addGuitar (studio);
    FretboardView view (studio);
    view.setSize (1280, 480);
    CHECK (view.neckSize() == fb::NeckSize::medium);

    int lastHeight = 0;
    for (const auto size : { fb::NeckSize::small, fb::NeckSize::medium, fb::NeckSize::large })
    {
        view.setNeckSize (size);
        auto* neck = view.neckComponent();
        REQUIRE (neck != nullptr);
        CHECK (neck->getHeight() == view.neckCanvasHeight());
        CHECK (neck->getHeight() > lastHeight);
        CHECK (neck->getBottom() < view.getHeight() - 100);   // room left below for tab and notation
        lastHeight = neck->getHeight();

        // First and last string rows are both hit (left click auditions on each).
        const auto spacing = fb::neckStringSpacing (size);
        for (const float rowCentre : { 0.5f, 5.5f })
        {
            const auto before = view.previewEventCount();
            const juce::Point<float> p { neck->getWidth() * 0.5f, 4.0f + spacing * rowCentre };
            neck->mouseDown (pressOn (*neck, p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier)));
            neck->mouseUp (pressOn (*neck, p, {}));
            CHECK (view.previewEventCount() == before + 2);
        }
        // A press in the reserved space below the neck plays nothing.
        const auto before = view.previewEventCount();
        const juce::Point<float> below { neck->getWidth() * 0.5f, (float) neck->getHeight() - 1.0f };
        neck->mouseDown (pressOn (*neck, below, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier)));
        neck->mouseUp (pressOn (*neck, below, {}));
        CHECK (view.previewEventCount() == before);
    }

    // Changing tuning re-measures the neck (4-string bass is shorter than 6-string guitar).
    view.setNeckSize (fb::NeckSize::medium);
    const auto guitarH = view.neckComponent()->getHeight();
    view.setTuningById ("bass-4");
    CHECK (view.neckComponent()->getHeight() <= guitarH);
    CHECK (studio.project().info.empty());   // a view preference never edits the song
}

// Increment 2 (S02): the Song info dialog's Save commits Song info and starting BPM as one undo step.
TEST_CASE ("S02 Song info and starting BPM save as one undo step and keep later tempo changes", "[songinfo][S02]")
{
    ScopedJuceGui gui;
    Studio studio;
    auto& song = studio.project();
    song.bpm = 100.0;
    song.tempoPoints = { { 32.0, 140.0 } };
    const auto beforeInfo = song.info;

    auto info = song.info;
    info[model::SongField::title] = "Quiet Harbor";
    info[model::SongField::stageName] = "Stage Test";
    REQUIRE (studio.setSongInfoAndTempo (info, 92.5));
    CHECK (song.bpm == 92.5);
    CHECK (song.info[model::SongField::title] == "Quiet Harbor");
    REQUIRE (song.tempoPoints.size() == 1);
    CHECK (song.tempoPoints.front().bpm == 140.0);   // later changes stay

    CHECK_FALSE (studio.setSongInfoAndTempo (info, 92.5));   // nothing changed: no extra undo step

    REQUIRE (studio.undo());
    CHECK (studio.project().bpm == 100.0);
    CHECK (studio.project().info == beforeInfo);
}

// Increment 3 (L02): the Studio commands keep the lock; locking keeps the on-screen draft; placement is one undo step.
TEST_CASE ("L02/L05 Studio lyrics sheet lock, save path and placement undo", "[lyrics][sheet][L02][L05]")
{
    ScopedJuceGui gui;
    Studio studio;
    REQUIRE (studio.setLyricsSheetText ("Draft one"));
    const std::string onScreen = "Draft two";
    REQUIRE (studio.setLyricsSheetLocked (true, &onScreen));
    CHECK (studio.project().lyricsSheet.text == "Draft two");
    CHECK (studio.project().lyricsSheet.locked);

    CHECK_FALSE (studio.setLyricsSheetText ("bypass"));
    auto info = studio.project().info;
    info[model::SongField::title] = "Quiet Harbor";
    REQUIRE (studio.setSongInfoTempoAndSheet (info, studio.project().bpm, "stale draft from the dialog"));
    CHECK (studio.project().lyricsSheet.text == "Draft two");   // info saved, sheet untouched
    CHECK (studio.project().info[model::SongField::title] == "Quiet Harbor");

    REQUIRE (studio.setLyricsSheetLocked (false));
    REQUIRE (studio.setLyricsSheetText ("Line A\nLine B"));

    const auto lanesBefore = studio.project().lyrics.size();
    const auto plan = model::lyrics::planPlacement (studio.project(), studio.project().lyricsSheet.text, 0.0, 1);
    REQUIRE (studio.placeLyricsSheet (plan) == 2);
    CHECK (studio.project().lyrics.size() == lanesBefore + 2);
    CHECK (studio.project().lyricsLaneShown);
    REQUIRE (studio.undo());
    CHECK (studio.project().lyrics.size() == lanesBefore);
    CHECK (studio.project().lyricsSheet.text == "Line A\nLine B");   // the sheet never syncs from the lane
}

// Increment 3: the dialog's editor cannot change a locked sheet by any path and the tab switch keeps one draft.
#include "views/SongInfoDialog.h"
TEST_CASE ("L02 Song info dialog Lyrics tab: lock gate on the editor, copy while locked, one draft across tabs", "[lyrics][sheet][dialog][L02]")
{
    ScopedJuceGui gui;
    Studio studio;
    SongInfoDialog dialog (studio, nullptr, SongInfoDialog::Mode::edit);
    dialog.setBounds (0, 0, 820, dialog.getHeight());
    dialog.showTab (SongInfoDialog::Tab::lyrics);
    REQUIRE (dialog.setDraftSheet ("[Verse]\nFirst line"));
    dialog.showTab (SongInfoDialog::Tab::info);
    dialog.showTab (SongInfoDialog::Tab::lyrics);
    CHECK (dialog.draftSheet() == "[Verse]\nFirst line");   // one draft across tab changes

    dialog.setSheetLocked (true);
    CHECK (studio.project().lyricsSheet.text == "[Verse]\nFirst line");   // locking stores what is shown
    CHECK (dialog.sheetTextEditor().isReadOnly());
    CHECK_FALSE (dialog.setDraftSheet ("replaced"));
    // A stale callback or programmatic paste with notification is rolled back by the gate.
    dialog.sheetTextEditor().setText ("pasted over", true);
    CHECK (dialog.draftSheet() == "[Verse]\nFirst line");   // even before the async change message arrives
    dialog.sheetTextEditor().onTextChange();   // the change message (or a stale callback) arrives
    CHECK (dialog.sheetTextEditor().getText() == "[Verse]\nFirst line");   // the gate rolled the editor back
    CHECK (studio.project().lyricsSheet.text == "[Verse]\nFirst line");
    dialog.copySheet();
   #if ! JUCE_LINUX
    CHECK (juce::SystemClipboard::getTextFromClipboard() == "[Verse]\nFirst line");
   #else
    if (juce::SystemStats::getEnvironmentVariable ("DISPLAY", {}).isNotEmpty())
        CHECK (juce::SystemClipboard::getTextFromClipboard() == "[Verse]\nFirst line");
   #endif

    dialog.previewPlacement();
    REQUIRE (dialog.placementPreview().has_value());
    CHECK (dialog.placementPreview()->lines.size() == 1);
    CHECK (dialog.placementSummary().contains ("1 line"));
}

// Screenshots for review (run with MS_UI_EVIDENCE_DIR set; hidden from the normal run).
TEST_CASE ("Evidence: Song info dialog tabs and Guitar neck sizes rendered to PNG", "[.evidence]")
{
    ScopedJuceGui gui;
    const auto dir = juce::SystemStats::getEnvironmentVariable ("MS_UI_EVIDENCE_DIR", {});
    if (dir.isEmpty())
        return;
    auto save = [&dir] (juce::Component& c, const juce::String& name)
    {
        const auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f);
        juce::File f = juce::File (dir).getChildFile (name);
        f.deleteFile();
        juce::FileOutputStream out (f);
        juce::PNGImageFormat().writeImageToStream (img, out);
    };
    Studio studio;
    auto& song = studio.project();
    song.info[model::SongField::title] = "Quiet Harbor";
    song.info[model::SongField::author] = "Test Author";
    song.info[model::SongField::released] = "EP";
    song.info[model::SongField::albumTitle] = "Small Hours";
    song.info[model::SongField::stageName] = "Stage Test";
    song.markers.clear();   // markers stay sorted by beat
    song.markers.push_back ({ song.newId(), 0.0, "Verse" });
    song.markers.push_back ({ song.newId(), 16.0, "Chorus" });
    {
        SongInfoDialog dialog (studio, nullptr, SongInfoDialog::Mode::edit);
        dialog.setBounds (0, 0, 820, dialog.getHeight());
        save (dialog, "songinfo-tab-info.png");
        dialog.showTab (SongInfoDialog::Tab::lyrics);
        (void) dialog.setDraftSheet (juce::String::fromUTF8 ("[Verse]\nHow\xe2\x80\x99" "d I let the harbor go\nLights along the water\n\n[Chorus]\nSmall hours, quiet harbor\n[Bridge]\nOne more line"));
        dialog.previewPlacement();
        save (dialog, "songinfo-tab-lyrics-preview.png");
        dialog.setSheetLocked (true);
        save (dialog, "songinfo-tab-lyrics-locked.png");
    }
    addGuitar (studio);
    for (const auto size : { model::fretboard::NeckSize::small, model::fretboard::NeckSize::medium, model::fretboard::NeckSize::large })
    {
        FretboardView view (studio);
        view.setNeckSize (size);
        view.setBounds (0, 0, 1280, 300);
        save (view, "guitar-neck-" + juce::String (std::string (model::fretboard::neckSizeId (size))) + ".png");
    }
}

// ---------------------------------------------------------------- Rack patterns (ADR-0204, increment 4)

#include "../../src/app/views/PatternView.h"
#include <ms/model/Patterns.h>

TEST_CASE ("R05: the Rack shows only the selected pattern's rows and clicks map to the visible order", "[rack][R05]")
{
    const juce::ScopedJuceInitialiser_GUI gui;
    ms::app::Studio studio;
    auto& song = studio.project();
    song.instruments.clear();
    song.patterns.clear();
    const auto kick = song.addInstrument ("Kick", ms::model::InstrumentKind::kick);
    const auto keys = song.addInstrument ("Keys", ms::model::InstrumentKind::synth);
    const auto drums = song.addPattern ("Drums");
    const auto piano = song.addPattern ("Keys and Pianos");
    song.findPattern (drums)->members = std::vector<ms::model::Id> { kick };
    song.findPattern (piano)->members = std::vector<ms::model::Id> { keys };
    studio.selectPattern (piano);
    studio.changed();

    ms::app::PatternView view (studio);
    view.setSize (1100, 400);
    CHECK (view.visibleRows() == std::vector<ms::model::Id> { keys });

    std::vector<ms::model::Id> opened;
    view.onOpenPianoRoll = [&] (ms::model::Id id) { opened.push_back (id); };
    studio.selectPattern (drums);
    CHECK (view.visibleRows() == std::vector<ms::model::Id> { kick });

    // Clone keeps the clone independent and selects it.
    view.cloneSelectedPattern();
    const auto clone = studio.selectedPattern();
    CHECK (clone != drums);
    CHECK (studio.project().findPattern (clone)->name == "Drums #2");
    CHECK (view.visibleRows() == std::vector<ms::model::Id> { kick });
    studio.undo();
    CHECK (studio.project().findPattern (clone) == nullptr);   // one undo step

    // + makes an empty pattern.
    view.addEmptyPattern();
    CHECK (view.visibleRows().empty());
}

TEST_CASE ("R06: adding a keys sound to a Drums pattern asks first; each answer behaves", "[rack][R06]")
{
    const juce::ScopedJuceInitialiser_GUI gui;
    ms::app::Studio studio;
    auto& song = studio.project();
    song.instruments.clear();
    song.patterns.clear();
    const auto drums = song.addPattern ("Drums");
    song.findPattern (drums)->role = "drums";
    song.findPattern (drums)->members = std::vector<ms::model::Id> {};
    const auto keysPattern = song.addPattern ("Keys and Pianos");
    song.findPattern (keysPattern)->role = "keys";
    song.findPattern (keysPattern)->members = std::vector<ms::model::Id> {};
    studio.selectPattern (drums);
    studio.changed();
    ms::app::PatternView view (studio);
    view.setSize (1100, 400);

    // Cancel: nothing added.
    view.addInstrumentTo ("gm:0:4", drums);
    REQUIRE (view.hasDestinationPrompt());
    CHECK (view.destinationPromptText() == "Electric Piano 1 is a keys sound. You selected Drums.");
    CHECK (view.destinationPromptChoices() == juce::StringArray { "Add to Keys and Pianos", "Add here anyway", "Cancel" });
    view.answerDestinationPrompt (2);
    CHECK (studio.project().instruments.empty());

    // Redirect: lands only in Keys and Pianos, which becomes selected.
    view.addInstrumentTo ("gm:0:4", drums);
    view.answerDestinationPrompt (0);
    REQUIRE (studio.project().instruments.size() == 1);
    const auto ep = studio.project().instruments.front().id;
    CHECK (studio.selectedPattern() == keysPattern);
    CHECK (ms::model::patterns::visibleInstruments (studio.project(), keysPattern) == std::vector<ms::model::Id> { ep });
    CHECK (ms::model::patterns::visibleInstruments (studio.project(), drums).empty());

    // Add here anyway: lands in Drums.
    view.addInstrumentTo ("gm:0:4", drums);
    view.answerDestinationPrompt (1);
    CHECK (ms::model::patterns::visibleInstruments (studio.project(), drums).size() == 1);

    // A matching sound never prompts.
    view.addInstrumentTo ("kick", drums);
    CHECK_FALSE (view.hasDestinationPrompt());
    CHECK (ms::model::patterns::visibleInstruments (studio.project(), drums).size() == 2);
}

TEST_CASE ("Evidence: Rack pattern list, scoped rows and Piano Roll buttons rendered to PNG", "[.evidence]")
{
    const juce::ScopedJuceInitialiser_GUI gui;
    const auto dir = juce::SystemStats::getEnvironmentVariable ("MS_UI_EVIDENCE_DIR", {});
    if (dir.isEmpty())
        return;
    ms::app::Studio studio;
    auto& song = studio.project();
    song.instruments.clear();
    song.patterns.clear();
    const auto kick = song.addInstrument ("Kick", ms::model::InstrumentKind::kick);
    const auto snare = song.addInstrument ("Snare", ms::model::InstrumentKind::snare);
    const auto hat = song.addInstrument ("Closed hat", ms::model::InstrumentKind::hat);
    const auto ep = song.addInstrument ("Electric Piano 1", ms::model::InstrumentKind::synth);
    const auto bass = song.addInstrument ("Bass synth", ms::model::InstrumentKind::synth);
    const auto drums = song.addPattern ("Drums");
    const auto keysP = song.addPattern ("Keys and Pianos");
    const auto bassP = song.addPattern ("Bass");
    song.findPattern (drums)->members = std::vector<ms::model::Id> { kick, snare, hat };
    song.findPattern (drums)->role = "drums";
    song.findPattern (keysP)->members = std::vector<ms::model::Id> { ep };
    song.findPattern (keysP)->role = "keys";
    song.findPattern (bassP)->members = std::vector<ms::model::Id> { bass };
    song.findPattern (bassP)->role = "bass";
    auto& lane = song.findPattern (drums)->steps[kick];
    lane.assign (16, 0);
    for (int i = 0; i < 16; i += 4) lane[static_cast<size_t> (i)] = 110;
    studio.selectPattern (drums);
    studio.changed();
    ms::app::PatternView view (studio);
    view.setSize (1200, 260);
    for (auto [pattern, name] : { std::pair { drums, "rack-drums.png" }, std::pair { keysP, "rack-keys.png" } })
    {
        auto* list = view.getChildComponent (0);
        for (auto* c : view.getChildren())
            if (c->getTitle() == "Patterns") list = c;
        REQUIRE (list != nullptr);
        REQUIRE (list->getTitle() == "Patterns");
        list->grabKeyboardFocus();
        const float y = pattern == drums ? 15.0f : 45.0f;
        list->mouseDown (pressOn (*list, { 45.0f, y }, juce::ModifierKeys::leftButtonModifier));
        REQUIRE (studio.selectedPattern() == pattern);
        const auto img = view.createComponentSnapshot (view.getLocalBounds(), true, 2.0f);
        juce::File f = juce::File (dir).getChildFile (name);
        f.deleteFile();
        juce::FileOutputStream out (f);
        juce::PNGImageFormat().writeImageToStream (img, out);
    }
}

// ---------------------------------------------------------------- Tablature editor (ADR-0205, increment 5)

#include <ms/model/Tablature.h>

TEST_CASE ("T03: typing frets writes pinned notes at the cursor; arrows, delete, techniques and undo", "[guitar][tab][T03]")
{
    ScopedJuceGui gui;
    Studio studio;
    addGuitar (studio);
    FretboardView view (studio);
    view.setSize (1280, 420);
    auto* tab = view.tabEditor();
    REQUIRE (tab != nullptr);
    const auto inst = studio.selectedInstrument();
    auto notesNow = [&] { auto* p = studio.project().findPattern (studio.selectedPattern()); return p->notes[inst]; };
    const auto before = notesNow().size();
    const auto previewsBefore = view.previewEventCount();

    // Showing the tab is not an edit.
    CHECK (notesNow().size() == before);

    // Open low E (string 0) at beat 0, then two-digit fret 12 on string 5 at beat 1.
    tab->setCursor (0, 0.0);
    tab->typeDigit (0);
    auto list = notesNow();
    REQUIRE (list.size() == before + 1);
    CHECK (list.back().key == 40);
    CHECK (list.back().tabString == 0);
    tab->setCursor (5, 1.0);
    tab->typeDigit (1);
    tab->typeDigit (2, false);   // the same entry: 12, editing the note just written, not a second note
    list = notesNow();
    REQUIRE (list.size() == before + 2);
    CHECK (list.back().key == 76);
    CHECK (view.previewEventCount() == previewsBefore);   // no audition from tab entry

    // Down arrow re-strings the selected note keeping its pitch (76 on string 4 = fret 17).
    tab->keyPressed (juce::KeyPress (juce::KeyPress::downKey));
    list = notesNow();
    CHECK (list.back().key == 76);
    CHECK (list.back().tabString == 4);
    const auto cells = tab->cells();
    const auto it = std::find_if (cells.begin(), cells.end(), [&] (const auto& c) { return c.note == list.back().id; });
    REQUIRE (it != cells.end());
    CHECK (it->fret == 17);

    // Techniques toggle on the selected note and survive a save and reopen of the note fields.
    tab->toggleTechnique ("Bend");
    tab->toggleTechnique ("Vibrato");
    list = notesNow();
    CHECK (list.back().tab.bend == 1);
    CHECK (list.back().tab.has (model::TabTechnique::vibrato));
    CHECK (tab->isTechniqueButtonOn ("Bend"));
    CHECK (tab->techniqueButtonLabel ("Bend").startsWith ("Bend "));
    tab->toggleTechnique ("Bend");
    CHECK (notesNow().back().tab.bend == 2);
    CHECK (tab->isTechniqueButtonOn ("Bend"));
    CHECK (tab->techniqueButtonLabel ("Bend") == "Bend full");
    tab->toggleTechnique ("Bend");
    CHECK (notesNow().back().tab.bend == 0);
    CHECK_FALSE (tab->isTechniqueButtonOn ("Bend"));
    CHECK (tab->techniqueButtonLabel ("Bend") == "Bend");
    tab->toggleTechnique ("Bend");
    tab->toggleTechnique ("Bend");
    CHECK (notesNow().back().tab.bend == 2);
    // The instrument remembers the tuning the pins were written in.
    CHECK (studio.project().findInstrument (inst)->tabTuning == "standard");

    // Delete, then undo brings the same note back.
    const auto id = notesNow().back().id;
    tab->keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));
    CHECK (notesNow().size() == before + 1);
    studio.undo();
    REQUIRE (notesNow().size() == before + 2);
    CHECK (notesNow().back().id == id);

    // A fret beyond the neck is refused with a message, nothing written.
    tab->setCursor (0, 2.0);
    tab->typeDigit (2);
    tab->typeDigit (5, false);   // 25 > 24: restarts as 5
    CHECK (notesNow().back().key == 45);
}

TEST_CASE ("T06: print layers render pages and the PDF write never damages an existing file", "[guitar][tab][print][T06]")
{
    ScopedJuceGui gui;
    Studio studio;
    addGuitar (studio);
    auto& song = studio.project();
    song.info[model::SongField::title] = "Quiet Harbor";
    song.lyricsSheet.text = "[Verse]\nThe tide rolls in\n\n[Chorus]\nAnd we sing\n";
    const auto inst = studio.selectedInstrument();
    auto* pattern = song.findPattern (studio.selectedPattern());
    REQUIRE (pattern != nullptr);
    for (int i = 0; i < 8; ++i)
    {
        model::Note n;
        n.id = song.newId();
        n.startBeat = i * 0.5;
        n.lengthBeats = 0.5;
        n.key = 52 + (i % 4) * 2;
        pattern->notes[inst].push_back (n);
    }
    const auto& tuning = model::fretboard::tuningById ("standard");
    CHECK (renderGuitarPrint (song, pattern, inst, tuning, 0, { false, false, false }).empty());   // all off
    const auto tabOnly = renderGuitarPrint (song, pattern, inst, tuning, 0, { false, true, false });
    const auto lyricsOnly = renderGuitarPrint (song, pattern, inst, tuning, 0, { false, false, true });
    const auto both = renderGuitarPrint (song, pattern, inst, tuning, 2, { false, true, true });
    CHECK (tabOnly.size() == 1);
    CHECK (lyricsOnly.size() == 1);
    CHECK (both.size() >= 1);

    const juce::TemporaryFile tmp (".pdf");
    const auto file = tmp.getFile();
    REQUIRE (file.replaceWithText ("existing"));
    CHECK_FALSE (writeGuitarPrintPdf (file, {}).ok());          // nothing to print: the old file stays
    CHECK (file.loadFileAsString() == "existing");
    REQUIRE (writeGuitarPrintPdf (file, both).ok());
    CHECK (file.loadFileAsString().startsWith ("%PDF"));

    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("MS_UI_EVIDENCE_DIR", {}); dir.isNotEmpty())
    {
        const juce::File d (dir);
        CHECK (writeGuitarPrintPdf (d.getChildFile ("print-tab.pdf"), tabOnly).ok());
        CHECK (writeGuitarPrintPdf (d.getChildFile ("print-lyrics.pdf"), lyricsOnly).ok());
        CHECK (writeGuitarPrintPdf (d.getChildFile ("print-tab-lyrics-capo2.pdf"), both).ok());
        for (auto [img, name] : { std::pair { tabOnly[0], "print-tab-page1.png" }, std::pair { both[0], "print-tab-lyrics-page1.png" } })
        {
            auto f = d.getChildFile (name);
            f.deleteFile();
            juce::FileOutputStream out (f);
            juce::PNGImageFormat().writeImageToStream (img, out);
        }
        // The Guitar dock with tab and techniques.
        pattern->notes[inst][1].tab.flags = model::TabTechnique::hammerOn;
        pattern->notes[inst][3].tab.bend = 1;
        pattern->notes[inst][5].tab.flags = model::TabTechnique::ghost;
        pattern->notes[inst][6].tab.flags = model::TabTechnique::palmMute;
        studio.changed();
        FretboardView view (studio);
        view.setSize (1280, 420);
        view.tabEditor()->selectNote (pattern->notes[inst][3].id);
        auto shot = view.createComponentSnapshot (view.getLocalBounds(), true, 2.0f);
        auto f = d.getChildFile ("guitar-tab-editor.png");
        f.deleteFile();
        juce::FileOutputStream out (f);
        juce::PNGImageFormat().writeImageToStream (shot, out);
    }
}

// ---------------------------------------------------------------- Syllables under notes (ADR-0206, increment 6)

#include "views/ScoreView.h"
#include "ProjectFile.h"
#include <ms/model/LyricAlign.h>

namespace
{
    // A melody pattern: "hap-py birth-day to you" over six notes, plus a guitar part on the same beats.
    struct SongWithMelody
    {
        model::Id melody = model::invalidId, guitar = model::invalidId, pattern = model::invalidId;
    };
    SongWithMelody makeMelodySong (Studio& studio)
    {
        auto& song = studio.project();
        SongWithMelody s;
        s.melody = song.addInstrument ("Lead vocal", model::InstrumentKind::synth);
        s.guitar = song.addInstrument ("Acoustic Steel", model::InstrumentKind::plucked);
        s.pattern = studio.selectedPattern();
        auto* pat = song.findPattern (s.pattern);
        const int keys[] { 67, 67, 69, 67, 72, 71 };
        for (int i = 0; i < 6; ++i)
        {
            model::Note n; n.id = song.newId(); n.startBeat = i * 0.5; n.lengthBeats = 0.5; n.key = keys[i];
            pat->notes[s.melody].push_back (n);
            model::Note gtr; gtr.id = song.newId(); gtr.startBeat = i * 0.5; gtr.lengthBeats = 0.5; gtr.key = 48 + i;
            pat->notes[s.guitar].push_back (gtr);
        }
        song.lyricsSheet.text = "[Verse]\nhap-py birth-day to you\n";
        song.info[model::SongField::title] = "Quiet Harbor";
        studio.changed();
        return s;
    }
}

TEST_CASE ("A04: Align to melody previews, applies as one undo step, and survives save and reopen", "[lyricalign][A04]")
{
    ScopedJuceGui gui;
    Studio studio;
    const auto s = makeMelodySong (studio);
    SongInfoDialog dialog (studio, nullptr, SongInfoDialog::Mode::edit);
    dialog.setSize (900, 700);
    CHECK (dialog.alignCandidates() == std::vector<model::Id> { s.melody, s.guitar });

    const auto preview = dialog.alignmentPreviewText (s.melody, 0);
    CHECK (preview.contains ("6 syllables, 6 melody notes"));
    CHECK (preview.contains ("hap -"));
    CHECK (studio.project().lyricAlignments.empty());   // preview changes nothing

    // An unsaved sheet edit blocks alignment (it would align text that is not stored).
    REQUIRE (dialog.setDraftSheet ("changed but not saved"));
    CHECK (dialog.alignmentPreviewText (s.melody, 0).startsWith ("Save the lyrics sheet first"));
    CHECK_FALSE (dialog.applyAlignment (s.melody, 0));
    REQUIRE (dialog.setDraftSheet (juce::String::fromUTF8 (studio.project().lyricsSheet.text.c_str())));

    REQUIRE (dialog.applyAlignment (s.melody, 0));
    REQUIRE (studio.project().lyricAlignments.size() == 1);
    CHECK (studio.project().lyricsSheet.text == "[Verse]\nhap-py birth-day to you\n");
    studio.undo();
    CHECK (studio.project().lyricAlignments.empty());
    studio.redo();
    REQUIRE (studio.project().lyricAlignments.size() == 1);

    // Save and reopen.
    const juce::TemporaryFile tmp (".mmsong");
    REQUIRE (app::saveProject (studio.project(), tmp.getFile()).ok());
    model::Project back;
    REQUIRE (app::loadProject (tmp.getFile(), back).ok());
    REQUIRE (back.lyricAlignments.size() == 1);
    // Note ids are reissued on load; the syllables follow their notes by position, start and key.
    CHECK (back.lyricAlignments[0].syllables.size() == 6);
    CHECK (back.lyricAlignments[0].syllables[1].text == "py");
    CHECK (back.lyricAlignments[0].syllables[1].note == back.findPattern (s.pattern)->notes[s.melody][1].id);
    CHECK (back.lyricsSheet.text == studio.project().lyricsSheet.text);
    CHECK (model::lyricalign::hashSheet (back.lyricsSheet.text) == back.lyricAlignments[0].sheetHash);
    CHECK (model::lyricalign::staleCount (back, back.lyricAlignments[0]) == 0);

    // Cloning the pattern carries the syllables onto the clone's own notes.
    const auto clone = model::patterns::clonePattern (studio.project(), s.pattern);
    model::lyricalign::remapClone (studio.project(), s.pattern, clone);
    const auto under = model::lyricalign::underlay (studio.project(), s.melody, clone);
    REQUIRE (under.size() == 6);
    CHECK (under.count (studio.project().findPattern (clone)->notes[s.melody][0].id) == 1);
}

TEST_CASE ("A05: the same syllables appear in Score, under the Guitar tab and in print", "[lyricalign][A05]")
{
    ScopedJuceGui gui;
    Studio studio;
    const auto s = makeMelodySong (studio);
    model::lyricalign::apply (studio.project(), model::lyricalign::plan (studio.project(), s.melody, s.pattern));
    studio.selectInstrument (s.melody);
    studio.changed();

    ScoreView score (studio);
    score.setSize (1100, 500);
    const auto& marks = score.canvas().lyricMarks();
    REQUIRE (marks.size() == 6);
    CHECK (marks.begin()->second.text == "hap");
    CHECK (marks.begin()->second.hyphen);

    const auto placed = model::lyricalign::placedInPattern (studio.project(), s.pattern);
    REQUIRE (placed.size() == 6);
    CHECK (placed[2].beat == 1.0);
    CHECK (placed[2].shown.text == "birth");

    const auto pages = renderGuitarPrint (studio.project(), studio.project().findPattern (s.pattern), s.guitar,
                                          model::fretboard::tuningById ("standard"), 0, { false, true, true });
    CHECK_FALSE (pages.empty());

    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("MS_UI_EVIDENCE_DIR", {}); dir.isNotEmpty())
    {
        const juce::File d (dir);
        auto savePng = [&d] (const juce::Image& img, const char* name)
        {
            auto f = d.getChildFile (name);
            f.deleteFile();
            juce::FileOutputStream out (f);
            juce::PNGImageFormat().writeImageToStream (img, out);
        };
        savePng (score.renderForPrint (1400), "score-with-syllables.png");
        CHECK (score.exportPdf (d.getChildFile ("score-with-syllables.pdf")).ok());
        CHECK (writeGuitarPrintPdf (d.getChildFile ("print-tab-with-syllables.pdf"), pages).ok());
        savePng (pages[0], "print-tab-with-syllables-page1.png");
        studio.selectInstrument (s.guitar);
        FretboardView view (studio);
        view.setSize (1280, 430);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), true, 2.0f), "guitar-tab-with-syllables.png");
    }
}

TEST_CASE ("Guitar and Starter track Song Info changes and undo", "[songinfo][rackfix]")
{
    ScopedJuceGui gui;
    Studio studio;
    auto info = studio.project().info;
    info[model::SongField::key] = "Bb";
    studio.setSongInfoAndTempo (info, 118.0);
    FretboardView guitar (studio);
    RhythmStarterView starter (studio);
    auto selected = [] (juce::Component& view, const juce::String& tooltip)
    {
        for (auto* child : view.getChildren())
            if (auto* box = dynamic_cast<juce::ComboBox*> (child))
                if (box->getTooltip() == tooltip)
                    return box->getText();
        return juce::String();
    };
    auto check = [&] (const char* root, const char* quality)
    {
        CHECK (selected (guitar, "Chord root for voicing lookup") == root);
        CHECK (selected (guitar, "Chord quality for voicing lookup") == quality);
        CHECK (selected (starter, "Song key tonic") == root);
        CHECK (selected (starter, "Scale / mode") == quality);
    };
    check ("Bb", "Major");
    info[model::SongField::key] = "Am";
    REQUIRE (studio.setSongInfoAndTempo (info, 118.0));
    check ("A", "Minor");
    REQUIRE (studio.undo());
    check ("Bb", "Major");
    guitar.setManualChord (7, model::harmony::Quality::major);
    info[model::SongField::key] = "Bb";
    info[model::SongField::title] = "Only the title changed";
    REQUIRE (studio.setSongInfoAndTempo (info, 118.0));
    CHECK (selected (guitar, "Chord root for voicing lookup") == "G");

    guitar.setVisible (true);
    starter.setVisible (true);
    check ("Bb", "Major");
    guitar.setManualChord (0, model::harmony::Quality::major);
    starter.configureForPreview (model::rhythm::Style::rnb, { 0, model::scale::Mode::major },
                                 4, model::starter::CompInstrument::keys, 123);
    check ("C", "Major");
    guitar.setVisible (false);
    starter.setVisible (false);
    guitar.setVisible (true);
    starter.setVisible (true);
    check ("Bb", "Major");
    info[model::SongField::key] = "Bbm";
    REQUIRE (studio.setSongInfoTempoAndSheet (info, 118.0, ""));
    check ("Bb", "Minor");
}
