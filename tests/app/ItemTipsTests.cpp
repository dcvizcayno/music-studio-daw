#include <ItemTips.h>
#include <ui/Tooltip.h>
#include <views/EffectPicker.h>

#include <ms/model/DrumStyles.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/MrInstruments.h>

#include <catch2/catch_test_macros.hpp>

#include <set>

using namespace ms;
using app::itemtips::Tip;

namespace
{
    /** The format every card shares: a title, one paragraph on what it is for, then one "Tip:" line. */
    void checkFormat (const juce::String& what, const Tip& tip)
    {
        INFO (what.toStdString());
        REQUIRE_FALSE (tip.isEmpty());
        const auto lines = juce::StringArray::fromLines (tip.body);
        REQUIRE (lines.size() == 2);
        CHECK (lines[0].isNotEmpty());
        CHECK (lines[1].startsWith ("Tip: "));
        for (const auto& line : lines)
        {
            CHECK (line.length() <= 170);
            CHECK ((line.endsWithChar ('.') || line.endsWithChar ('!') || line.endsWithChar ('?')));
            CHECK_FALSE (line.containsChar (0x2014));
        }
        // The text must not start by saying the title again.
        CHECK_FALSE (tip.body.startsWithIgnoreCase (tip.title + ":"));
        // The title survives the way through a plain tooltip string.
        juce::Component row;
        CHECK (ui::tooltip::describe (row, app::itemtips::tooltipText (tip)) == ui::tooltip::Text { tip.title, tip.body });
    }
}

TEST_CASE ("Every built-in effect has a tooltip card of its own (ADR-0227)", "[app][itemtips]")
{
    std::set<juce::String> bodies;
    for (const auto type : dsp::allEffectTypes)
    {
        const auto tip = app::itemtips::forEffect (type);
        checkFormat (dsp::toString (type), tip);
        CHECK (tip.title == juce::String (dsp::displayName (type)));
        CHECK (bodies.insert (tip.body).second);
    }
}

TEST_CASE ("Every Mr Instrument has a tooltip card of its own (ADR-0227)", "[app][itemtips]")
{
    std::set<juce::String> bodies;
    for (const auto& lead : model::instruments::leads())
    {
        const auto tip = app::itemtips::forSound ("mr:" + juce::String (lead.familyId));
        checkFormat (lead.familyId, tip);
        CHECK (tip.title.startsWith (lead.displayName));
        CHECK (tip.title.endsWith (lead.exampleName));
        CHECK (bodies.insert (tip.body).second);
    }
    CHECK (bodies.size() == 65);
}

TEST_CASE ("Every General MIDI sound, kit and drum style has a tooltip card (ADR-0227)", "[app][itemtips]")
{
    for (int p = 0; p < 128; ++p)
    {
        const auto spec = "gm:0:" + juce::String (p);
        const auto tip = app::itemtips::forSound (spec);
        checkFormat (spec, tip);
        CHECK (tip.title == juce::String (model::gm::soundName (0, p)));
    }
    for (const auto& kit : model::gm::kits())
    {
        const auto spec = "gm:128:" + juce::String (kit.program);
        checkFormat (spec, app::itemtips::forSound (spec));
    }
    for (const auto kind : { model::InstrumentKind::kick, model::InstrumentKind::snare })
        for (const auto& style : model::drums::stylesFor (kind))
        {
            const auto spec = juce::String (model::toString (kind)) + ":" + style.id;
            checkFormat (spec, app::itemtips::forSound (spec));
        }
}

TEST_CASE ("Sounds the app does not know get no tooltip card (ADR-0227)", "[app][itemtips]")
{
    for (const auto* spec : { "", "mr:mr.nobody", "gm:0:128", "gm:0:-1", "gm:5:0", "gm:128:99", "gm:", "kick:nope", "plugin:/a/b.vst3", "sample:/a.wav" })
    {
        INFO (spec);
        CHECK (app::itemtips::forSound (spec).isEmpty());
        CHECK (app::itemtips::tooltipText (app::itemtips::forSound (spec)).isEmpty());
    }
}

TEST_CASE ("Rows in the Add effect list show the effect's tooltip card (ADR-0227)", "[app][itemtips]")
{
    app::EffectPicker picker ([] (app::EffectPicker::Choice) {});
    picker.setSize (320, 600);
    REQUIRE (picker.resultCount() == static_cast<int> (dsp::allEffectTypes.size()));
    auto* model = picker.resultsList().getListBoxModel();
    REQUIRE (model != nullptr);
    for (int row = 0; row < picker.resultCount(); ++row)
        CHECK (model->getTooltipForRow (row) == app::itemtips::tooltipText (app::itemtips::forEffect (*picker.itemAt (row)->builtIn)));
    CHECK (model->getTooltipForRow (-1).isEmpty());
    CHECK (model->getTooltipForRow (picker.resultCount()).isEmpty());
}
