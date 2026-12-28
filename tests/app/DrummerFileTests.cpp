#include <DrummerFile.h>
#include <MidiExport.h>
#include <ProjectFile.h>

#include <ms/model/PadDrummer.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms;
namespace dr = ms::model::drummer;

namespace
{
    dr::Kit editedKit()
    {
        auto kit = dr::makeKit ("hiphop");
        auto& p = kit.pads[5];
        p.name = "Clap \xc3\x84";
        p.volume = 0.5f;
        p.pan = -0.25f;
        p.pitch = 3.0f;
        p.solo = p.muted = true;
        p.scaleVolume = p.lockLayers = false;
        p.cut = 3;
        p.cutBy = 4;
        p.output = 2;
        p.layerPlay = dr::LayerPlay::randomFresh;
        p.volumeEnv = { true, 0.5f, 1.0f, 0.25f, 2.0f, 0.5f, -0.5f, 0.75f, 1.0f };
        p.panEnv.on = true;
        p.panEnv.amount = -0.5f;
        p.layers = { { "/samples/\xc3\xa4.wav", {}, 0.5f, 0.5f, -2.0f, true, 1, 60 }, { "/samples/b.wav", {}, 1.0f, 0.0f, 0.0f, false, 61, 127 } };
        return kit;
    }
}

TEST_CASE ("Mr Drummer survives a song save and load", "[songfile][drummer]")
{
    model::Project song;
    const auto id = song.addInstrument ("Mr Drummer", model::InstrumentKind::drummer);
    song.findInstrument (id)->drummer = editedKit();
    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (song), loaded).ok());
    const auto* inst = loaded.findInstrument (id);
    REQUIRE (inst != nullptr);
    CHECK (inst->kind == model::InstrumentKind::drummer);
    REQUIRE (inst->drummer.has_value());
    CHECK (*inst->drummer == editedKit());
}

TEST_CASE ("Mr Drummer kit files keep samples that sit beside them, wherever the folder goes", "[drummer]")
{
    const auto root = juce::File::createTempFile ("kits");
    const auto a = root.getChildFile ("a"), b = root.getChildFile ("b");
    REQUIRE (a.getChildFile ("samples").createDirectory());
    REQUIRE (a.getChildFile ("samples/kick.wav").replaceWithText ("x"));
    auto kit = editedKit();
    kit.pads[6].layers = { { "C:\\samples\\snare.wav" } };   // another system's path is left alone
    kit.pads[0].layers = { { a.getChildFile ("samples/kick.wav").getFullPathName().toStdString() } };
    const auto file = a.getChildFile ("Mine.msdrumkit");
    REQUIRE (app::drummerFile::save (kit, file).ok());
    REQUIRE (a.copyDirectoryTo (b));
    juce::String error;
    const auto loaded = app::drummerFile::load (b.getChildFile ("Mine.msdrumkit"), error);
    REQUIRE (loaded.has_value());
    CHECK (loaded->name == "Mine");
    CHECK (loaded->preset.empty());
    CHECK (juce::File (juce::String (loaded->pads[0].layers[0].file)) == b.getChildFile ("samples/kick.wav"));
    CHECK (loaded->pads[5].output == dr::ownOutput);   // mixer channels belong to the song
    CHECK (loaded->pads[5].layers == kit.pads[5].layers);
    CHECK (loaded->pads[6].layers == kit.pads[6].layers);

    const auto bad = a.getChildFile ("bad.msdrumkit");
    REQUIRE (bad.replaceWithText ("{\"hello\": 1}"));
    CHECK_FALSE (app::drummerFile::load (bad, error).has_value());
    CHECK (error.isNotEmpty());
    REQUIRE (bad.replaceWithText ("{\"version\": 99, \"pads\": []}"));
    CHECK_FALSE (app::drummerFile::load (bad, error).has_value());
    (void) root.deleteRecursively();
}

TEST_CASE ("Mr Drummer: nonsense in a file becomes a usable kit", "[drummer]")
{
    const auto kit = app::drummerFile::fromVar (juce::JSON::parse (
        R"({"pads":[{"note":"x","volume":1e40,"layers":[{"sound":"gm:0:36:127","low":500,"high":-3},{}]},7,null]})"));
    REQUIRE (kit.pads.size() == static_cast<size_t> (dr::padCount));
    REQUIRE (kit.pads[0].layers.size() == 1);
    CHECK (kit.pads[0].volume <= 1.25f);
    CHECK (kit.pads[0].layers[0].lowVelocity <= kit.pads[0].layers[0].highVelocity);
}
