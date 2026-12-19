#include <ProjectFile.h>
#include <Studio.h>
#include <ui/LookAndFeel.h>
#include <views/InstrumentBrand.h>
#include <views/InstrumentPicker.h>
#include <views/MrInstrumentEditor.h>

#include <ms/model/MrInstruments.h>
#include <ms/model/Project.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <set>

using namespace ms;
using namespace ms::app;
namespace mi = ms::model::instruments;

namespace
{
    struct ScopedJuceGui
    {
        juce::ScopedJuceInitialiser_GUI gui;
        ms::ui::StudioLookAndFeel laf;
        ScopedJuceGui()  { juce::LookAndFeel::setDefaultLookAndFeel (&laf); }
        ~ScopedJuceGui() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }
    };
}

TEST_CASE ("I02: InstrumentPicker exposes all 65 leads without menu ID collisions and adds/probes cleanly", "[mrinstruments][I02]")
{
    ScopedJuceGui gui;
    Studio studio;

    juce::PopupMenu menu;
    constexpr int firstId = 100;
    instrumentpicker::addItems (menu, studio, firstId, true);

    // Every one of the 65 leads resolves cleanly from its menu ID without colliding with GM or legacy ranges.
    const auto& allLeads = mi::leads();
    REQUIRE (allLeads.size() == 65);
    std::set<juce::String> specs;
    for (size_t i = 0; i < allLeads.size(); ++i)
    {
        const int itemId = firstId + 1600 + static_cast<int> (i);
        const auto spec = instrumentpicker::specFor (itemId, studio, firstId, true);
        REQUIRE (spec == "mr:" + juce::String (allLeads[i].familyId));
        CHECK (specs.insert (spec).second);

        const auto probed = instrumentpicker::probe (spec);
        REQUIRE (probed.has_value());
        CHECK (probed->kind == model::InstrumentKind::mrInstrument);
        CHECK (probed->name == allLeads[i].displayName);
    }

    // Adding pilots P03 Mr Pocket, P01 Mr Ivory, P20 Mr Neon Mile creates independent MrInstrument entries.
    const auto idPocket = instrumentpicker::addFromSpec (studio, "mr:mr.pocket");
    const auto idIvory  = instrumentpicker::addFromSpec (studio, "mr:mr.ivory");
    const auto idNeon   = instrumentpicker::addFromSpec (studio, "mr:mr.neon-mile");
    REQUIRE (idPocket != model::invalidId);
    REQUIRE (idIvory  != model::invalidId);
    REQUIRE (idNeon   != model::invalidId);
    CHECK (studio.project().findInstrument (idPocket)->mrInstrument->familyId == "mr.pocket");
    CHECK (studio.project().findInstrument (idIvory)->mrInstrument->familyId  == "mr.ivory");
    CHECK (studio.project().findInstrument (idNeon)->mrInstrument->familyId   == "mr.neon-mile");
}

TEST_CASE ("I04/I05/I11/I13: MrInstrumentEditor hover-wheel, A/B, section locks, 1-undo generator and hidden analysis sleep", "[mrinstruments][I04][I05][I11][I13]")
{
    ScopedJuceGui gui;
    Studio studio;
    const auto id = instrumentpicker::addFromSpec (studio, "mr:mr.pocket");
    REQUIRE (id != model::invalidId);
    studio.changed();

    MrInstrumentEditor editor (studio, id);
    editor.setBounds (0, 0, MrInstrumentEditor::defaultWidth, MrInstrumentEditor::defaultHeight);

    // Exact 8 macro labels from Appendix for P03 Mr Pocket.
    CHECK (editor.macroLabelText (0) == "Pluck");
    CHECK (editor.macroLabelText (1) == "Body");
    CHECK (editor.macroLabelText (2) == "Tone");
    CHECK (editor.macroLabelText (3) == "Mute");
    CHECK (editor.macroLabelText (4) == "Slide");
    CHECK (editor.macroLabelText (5) == "Growl");
    CHECK (editor.macroLabelText (6) == "Sub");
    CHECK (editor.macroLabelText (7) == "Drive");

    // I05: Immediate unfocused hover-wheel over rim, center, label and readout without click or focus change.
    auto* mc = editor.macroControl (0);
    REQUIRE (mc != nullptr);
    const auto b = mc->getLocalBounds().toFloat();
    const float v0 = editor.macroValue (0);
    const juce::MouseWheelDetails up { 0.0f, 1.0f, false, false, false, false };
    const auto now = juce::Time::getCurrentTime();
    for (const auto pt : { juce::Point<float> (b.getCentreX(), 8.0f),          // label
                           juce::Point<float> (b.getCentreX(), b.getCentreY()), // center
                           juce::Point<float> (b.getX() + 14.0f, b.getCentreY()), // rim
                           juce::Point<float> (b.getCentreX(), b.getBottom() - 6.0f) }) // readout
    {
        const float before = editor.macroValue (0);
        const juce::MouseEvent ev (juce::Desktop::getInstance().getMainMouseSource(), pt, juce::ModifierKeys(),
                                   0.0f, 0.0f, 0.0f, 0.0f, 0.0f, mc, mc, now, pt, now, 0, false);
        mc->mouseWheelMove (ev, up);
        CHECK (editor.macroValue (0) > before);
        CHECK_FALSE (mc->hasKeyboardFocus (true));
    }
    CHECK (editor.macroValue (0) > v0 + 0.15f);

    // I04: A/B switch isolates banks & A->B copies cleanly.
    const float valA = editor.macroValue (0);
    editor.toggleAB (true);
    CHECK (studio.project().findInstrument (id)->mrInstrument->bankBActive);
    editor.copyAB (false);
    editor.toggleAB (false);
    CHECK_FALSE (studio.project().findInstrument (id)->mrInstrument->bankBActive);
    CHECK (std::abs (editor.macroValue (0) - studio.project().findInstrument (id)->mrInstrument->bankB[0]) < 1.0e-4f);
    (void) valA;

    // I04: Section locks survive preset switching.
    editor.setSectionLock (true, true, true, true);
    const float lockedCutoff = studio.project().findInstrument (id)->mrInstrument->voiceCutoffHz;
    editor.selectPresetIndex (2);
    CHECK (studio.project().findInstrument (id)->mrInstrument->voiceCutoffHz == lockedCutoff);

    // I11: Send Pattern to Piano Roll commits notes in 1 atomic undo step.
    const auto patId = studio.selectedPattern();
    REQUIRE (studio.project().findPattern (patId) != nullptr);
    const auto notesBefore = studio.project().findPattern (patId)->notes[id].size();
    REQUIRE (editor.sendGeneratorPatternToPianoRoll());
    CHECK (studio.project().findPattern (patId)->notes[id].size() > notesBefore);
    REQUIRE (studio.undo());
    CHECK (studio.project().findPattern (patId)->notes[id].size() == notesBefore);

    // I13: Hidden editor never runs the analysis timer.
    editor.setViewMode (MrInstrumentEditor::ViewMode::edit);
    editor.setEditPage (MrInstrumentEditor::EditPage::analysis);
    CHECK_FALSE (editor.isAnalysisTimerRunning());   // offscreen (not showing) -> timer MUST stay stopped
}

TEST_CASE ("B11/I18: Legacy 5 families, duplicate MrInstruments, unknown future fields and missing definition survive save/reopen", "[mrinstruments][B11][I18]")
{
    model::Project p;
    // All 5 legacy branded families
    const auto polyId    = p.addInstrument ("Lead Keys", model::InstrumentKind::synth);
    const auto pluckId   = p.addInstrument ("Verse Guitar", model::InstrumentKind::plucked);
    const auto drumId    = p.addInstrument ("Main Kick", model::InstrumentKind::kick);
    const auto bankId    = p.addInstrument ("Grand GM", model::InstrumentKind::soundfont);
    const auto sampId    = p.addInstrument ("Vocal Chop", model::InstrumentKind::sampler);

    // Two duplicate P03 Mr Pocket instances with distinct macros
    const auto p3a = p.addInstrument ("Bass A", model::InstrumentKind::mrInstrument);
    const auto p3b = p.addInstrument ("Bass B", model::InstrumentKind::mrInstrument);
    p.findInstrument (p3a)->preset = "mr.pocket";
    p.findInstrument (p3a)->mrInstrument = mi::defaultStateForFamily ("mr.pocket");
    p.findInstrument (p3a)->mrInstrument->macros[0] = 0.91f;
    p.findInstrument (p3a)->mrInstrument->postFilterOn = true;
    p.findInstrument (p3a)->mrInstrument->postFilter = mi::PostFilterMode::vowel;
    p.findInstrument (p3a)->mrInstrument->unknownFieldsJson = "{\"futureHarmonicBoost\":0.75}";

    p.findInstrument (p3b)->preset = "mr.pocket";
    p.findInstrument (p3b)->mrInstrument = mi::defaultStateForFamily ("mr.pocket");
    p.findInstrument (p3b)->mrInstrument->macros[0] = 0.22f;

    // Missing definition placeholder
    const auto missId = p.addInstrument ("Future Pack", model::InstrumentKind::mrInstrument);
    p.findInstrument (missId)->preset = "mr.uninstalled-pack";
    p.findInstrument (missId)->mrInstrument = mi::defaultStateForFamily ("mr.uninstalled-pack");

    const juce::TemporaryFile tmp (".mssong");
    REQUIRE (app::saveProject (p, tmp.getFile()).ok());

    model::Project loaded;
    REQUIRE (app::loadProject (tmp.getFile(), loaded).ok());

    // Legacy families completely intact
    CHECK (loaded.findInstrument (polyId)->kind  == model::InstrumentKind::synth);
    CHECK (loaded.findInstrument (pluckId)->kind == model::InstrumentKind::plucked);
    CHECK (loaded.findInstrument (drumId)->kind  == model::InstrumentKind::kick);
    CHECK (loaded.findInstrument (bankId)->kind  == model::InstrumentKind::soundfont);
    CHECK (loaded.findInstrument (sampId)->kind  == model::InstrumentKind::sampler);

    // Duplicate instances keep independent state + unknown future fields
    REQUIRE (loaded.findInstrument (p3a)->mrInstrument.has_value());
    REQUIRE (loaded.findInstrument (p3b)->mrInstrument.has_value());
    CHECK (std::abs (loaded.findInstrument (p3a)->mrInstrument->macros[0] - 0.91f) < 1.0e-4f);
    CHECK (std::abs (loaded.findInstrument (p3b)->mrInstrument->macros[0] - 0.22f) < 1.0e-4f);
    CHECK (loaded.findInstrument (p3a)->mrInstrument->postFilter == mi::PostFilterMode::vowel);
    CHECK (loaded.findInstrument (p3a)->mrInstrument->unknownFieldsJson.find ("futureHarmonicBoost") != std::string::npos);

    // Missing definition never silently falls back to synth
    REQUIRE (loaded.findInstrument (missId)->kind == model::InstrumentKind::mrInstrument);
    REQUIRE (loaded.findInstrument (missId)->mrInstrument.has_value());
    CHECK (loaded.findInstrument (missId)->mrInstrument->missingDefinition);
    CHECK (loaded.findInstrument (missId)->mrInstrument->familyId == "mr.uninstalled-pack");
}
