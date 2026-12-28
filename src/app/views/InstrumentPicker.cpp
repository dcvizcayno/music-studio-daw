#include "InstrumentPicker.h"
#include "InstrumentBrand.h"

#include <ms/dsp/PluckedString.h>
#include <ms/engine/SoundFonts.h>
#include <ms/model/DrumStyles.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/MrInstruments.h>

#include <algorithm>
#include <array>
#include <map>
#include <tuple>

namespace ms::app::instrumentpicker
{
    namespace
    {
        // Offsets from firstId (mrAt sits cleanly above gmAt's 1000..1599 range; zero collisions).
        constexpr int drumsAt = 1, synthsAt = 10, browseAt = 20, sampleAt = 21, kickStylesAt = 30, snareStylesAt = 40,
                      pluckedAt = 50, pluginsAt = 100, rackAt = 600, drummerAt = 60, gmAt = 1000, mrAt = 1600;
        constexpr int maxListed = 400;   // scanned plugins and rack instruments each

        const std::map<int, const char*>& builtInSpecs()
        {
            static const std::map<int, const char*> specs {
                { drumsAt + 0, "kick" }, { drumsAt + 1, "snare" }, { drumsAt + 2, "clap" }, { drumsAt + 3, "hat" },
                { drumsAt + 4, "openHat" }, { drumsAt + 5, "tom" },
                { synthsAt + 0, "synth:bass" }, { synthsAt + 1, "synth:keys" }, { synthsAt + 2, "synth:lead" }, { synthsAt + 3, "synth:pad" },
                { pluckedAt + 0, "plucked:steel" }, { pluckedAt + 1, "plucked:nylon" }, { pluckedAt + 2, "plucked:muted" },
                { pluckedAt + 3, "plucked:bass" }, { pluckedAt + 4, "plucked:harp" } };
            return specs;
        }

        std::vector<const engine::PluginEntry*> scannedInstruments (Studio& studio)
        {
            std::vector<const engine::PluginEntry*> out;
            for (const auto& e : studio.pluginCatalog().entries())
                if (e.isInstrument && studio.isPluginVisibleInPickers (e) && static_cast<int> (out.size()) < maxListed)
                    out.push_back (&e);
            std::sort (out.begin(), out.end(), [] (const auto* a, const auto* b) { return a->name.compareNatural (b->name) < 0; });
            return out;
        }
    }

    void addItems (juce::PopupMenu& menu, Studio& studio, int firstId, bool withRack)
    {
        if (withRack && ! studio.project().instruments.empty())
        {
            juce::PopupMenu rack;
            int i = 0;
            for (const auto& inst : studio.project().instruments)
                if (i < maxListed)
                    rack.addItem (firstId + rackAt + i++, juce::String::fromUTF8 (inst.name.c_str()));
            menu.addSubMenu ("From the rack", rack);
            menu.addSeparator();
        }

        juce::PopupMenu gmSounds;
        addGeneralMidiItems (gmSounds, firstId + gmAt);
        juce::PopupMenu drums;
        drums.addItem (firstId + drumsAt + 0, "Kick");
        drums.addItem (firstId + drumsAt + 1, "Snare");
        drums.addItem (firstId + drumsAt + 2, "Clap");
        drums.addItem (firstId + drumsAt + 3, "Closed hat");
        drums.addItem (firstId + drumsAt + 4, "Open hat");
        drums.addItem (firstId + drumsAt + 5, "Tom");
        // Kick and snare styles (ADR-0095).
        drums.addSeparator();
        for (const auto [kind, at, title] : { std::tuple { model::InstrumentKind::kick, kickStylesAt, "Kick styles" },
                                              std::tuple { model::InstrumentKind::snare, snareStylesAt, "Snare styles" } })
        {
            juce::PopupMenu styles;
            int i = 0;
            for (const auto& style : model::drums::stylesFor (kind))
                styles.addItem (firstId + at + i++, style.name);
            drums.addSubMenu (title, styles);
        }
        juce::PopupMenu synths;
        synths.addItem (firstId + synthsAt + 0, "Bass synth");
        synths.addItem (firstId + synthsAt + 1, "Keys");
        synths.addItem (firstId + synthsAt + 2, "Lead");
        synths.addItem (firstId + synthsAt + 3, "Pad");

        juce::PopupMenu plucked;
        const auto& plPresets = dsp::plucked::presets();
        for (size_t i = 0; i < plPresets.size(); ++i)
            plucked.addItem (firstId + pluckedAt + static_cast<int> (i), plPresets[i].name);

        // 65 separately selectable Mr Instruments grouped by musical family (ADR-0207).
        juce::PopupMenu mrCollection;
        {
            using E = model::instruments::EditorFamily;
            struct Group { const char* title; juce::PopupMenu sub; };
            std::array<Group, 7> groups {{
                { "Keys & Pianos", {} },
                { "Guitars & Plucks", {} },
                { "Bass & 808", {} },
                { "Drums, Kits & Slicers", {} },
                { "Strings, Winds & Brass", {} },
                { "Vocals & Orchestra", {} },
                { "Synths, Wavetables & Sound Design", {} }
            }};
            auto groupIndex = [] (E e) noexcept -> size_t
            {
                switch (e)
                {
                    case E::concertPiano: case E::electricKeys: case E::organ: case E::malletsBells: return 0;
                    case E::acousticGuitar: case E::electricGuitar: case E::pluckedVoices:           return 1;
                    case E::bassGuitar: case E::sub808: case E::bassSynth:                           return 2;
                    case E::drumKit: case E::percussion: case E::loopSlicer:                         return 3;
                    case E::bowedStrings: case E::winds: case E::brass:                              return 4;
                    case E::vocalEnsemble: case E::orchestralLayers:                                 return 5;
                    default:                                                                         return 6;
                }
            };
            const auto& allLeads = model::instruments::leads();
            for (size_t i = 0; i < allLeads.size(); ++i)
            {
                const auto& d = allLeads[i];
                const juce::String label = juce::String (d.displayName) + "  -  " + d.exampleName;
                groups[groupIndex (d.editor)].sub.addItem (firstId + mrAt + static_cast<int> (i), label);
            }
            for (const auto& grp : groups)
                mrCollection.addSubMenu (grp.title, grp.sub);
        }

        juce::PopupMenu drummer;
        int kitIndex = 0;
        for (const auto& kit : model::drummer::kitPresets())
            drummer.addItem (firstId + drummerAt + kitIndex++, kit.name);

        menu.addSubMenu (juce::String (instrumentBrand::drummer) + " (drum pads)", drummer);
        menu.addSubMenu (juce::String (instrumentBrand::collection) + " (65 leads)", mrCollection);
        menu.addSubMenu (juce::String (instrumentBrand::bank) + " (General MIDI)", gmSounds);
        menu.addSubMenu (instrumentBrand::drums, drums);
        menu.addSubMenu (juce::String (instrumentBrand::poly) + " (Studio Synth)", synths);
        menu.addSubMenu (juce::String (instrumentBrand::pluck) + " (Modeled Strings)", plucked);
        menu.addItem (firstId + sampleAt, juce::String (instrumentBrand::sampler) + " (choose a sample)...");
        menu.addSeparator();

        const auto plugins = scannedInstruments (studio);
        if (! plugins.empty())
        {
            juce::PopupMenu found;
            for (size_t i = 0; i < plugins.size(); ++i)
                found.addItem (firstId + pluginsAt + static_cast<int> (i),
                               plugins[i]->name + (plugins[i]->vendor.isNotEmpty() ? "  (" + plugins[i]->vendor + ")" : juce::String()));
            menu.addSubMenu ("Plugin instruments", found);
        }
        menu.addItem (firstId + browseAt, "Plugin instrument from file...");
    }

    juce::String specFor (int r, Studio& studio, int firstId, bool withRack)
    {
        if (r < firstId || r >= firstId + idCount)
            return {};
        const auto offset = r - firstId;
        const auto& allLeads = model::instruments::leads();
        if (offset >= mrAt && offset < mrAt + static_cast<int> (allLeads.size()))
            return "mr:" + juce::String (allLeads[static_cast<size_t> (offset - mrAt)].familyId);
        if (const auto gm = generalMidiChoice (r, firstId + gmAt))
            return "gm:" + juce::String (gm->first) + ":" + juce::String (gm->second);
        if (const auto it = builtInSpecs().find (offset); it != builtInSpecs().end())
            return it->second;
        for (const auto [kind, at] : { std::pair { model::InstrumentKind::kick, kickStylesAt }, std::pair { model::InstrumentKind::snare, snareStylesAt } })
        {
            const auto& styles = model::drums::stylesFor (kind);
            if (offset >= at && offset < at + static_cast<int> (styles.size()))
                return juce::String (model::toString (kind)) + ":" + styles[static_cast<size_t> (offset - at)].id;
        }
        if (const auto& kits = model::drummer::kitPresets(); offset >= drummerAt && offset < drummerAt + static_cast<int> (kits.size()))
            return "drummer:" + juce::String (kits[static_cast<size_t> (offset - drummerAt)].id);
        if (offset == browseAt)
            return "browse";
        if (offset == sampleAt)
            return "browseSample";
        if (offset >= pluginsAt && offset < pluginsAt + maxListed)
        {
            const auto plugins = scannedInstruments (studio);
            const auto i = static_cast<size_t> (offset - pluginsAt);
            return i < plugins.size() ? "plugin:" + plugins[i]->path : juce::String();
        }
        if (withRack && offset >= rackAt && offset < rackAt + maxListed)
        {
            const auto& rack = studio.project().instruments;
            const auto i = static_cast<size_t> (offset - rackAt);
            return i < rack.size() ? "rack:" + juce::String (static_cast<juce::int64> (rack[i].id)) : juce::String();
        }
        return {};
    }

    void resolve (const juce::String& spec, std::function<void (juce::String)> done)
    {
        if (spec.isEmpty() || ! done)
            return;
        if (spec == "browseSample")
        {
            auto chooser = std::make_shared<juce::FileChooser> ("Choose a sample", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [chooser, done = std::move (done)] (const juce::FileChooser& fc)
                                  {
                                      if (fc.getResult() != juce::File())
                                          done ("sample:" + fc.getResult().getFullPathName());
                                  });
            return;
        }
        if (spec != "browse")
        {
            done (spec);
            return;
        }
        auto chooser = std::make_shared<juce::FileChooser> ("Choose a plugin instrument", juce::File(), "*.vst3;*.clap;*.component;*.lv2");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectDirectories,
                              [chooser, done = std::move (done)] (const juce::FileChooser& fc)
                              {
                                  if (fc.getResult() != juce::File())
                                      done ("plugin:" + fc.getResult().getFullPathName());
                              });
    }

    void show (juce::Component* target, Studio& studio, bool withRack, std::function<void (juce::String)> done)
    {
        constexpr int firstId = 1;
        juce::PopupMenu m;
        addItems (m, studio, firstId, withRack);
        auto options = juce::PopupMenu::Options();
        if (target != nullptr)
            options = options.withTargetComponent (target);
        m.showMenuAsync (options, [&studio, withRack, done = std::move (done)] (int r)
        {
            resolve (specFor (r, studio, firstId, withRack), done);
        });
    }

    model::Id addFromSpec (Studio& studio, const juce::String& spec)
    {
        auto& song = studio.project();
        if (spec.startsWith ("rack:"))
        {
            const auto id = static_cast<model::Id> (spec.fromFirstOccurrenceOf ("rack:", false, false).getLargeIntValue());
            return song.findInstrument (id) != nullptr ? id : model::invalidId;
        }

        const auto mixerBefore = song.mixer.size();
        if (static_cast<int> (song.mixer.size()) >= model::Project::maxMixerChannels)
            studio.setMessage ("All " + juce::String (model::Project::maxMixerChannels - 1) + " mixer channels are used; the new instrument goes to the master.");

        model::Id id = model::invalidId;
        if (spec.startsWith ("sample:"))
        {
            const juce::File file (spec.fromFirstOccurrenceOf ("sample:", false, false));
            if (! file.existsAsFile())
            {
                studio.setMessage ("Cannot find the sample " + file.getFullPathName());
                return model::invalidId;
            }
            id = song.addInstrument (file.getFileNameWithoutExtension().toStdString(), model::InstrumentKind::sampler);
            song.findInstrument (id)->sampler.file = file.getFullPathName().toStdString();
            song.changed();
            for (const auto& p : studio.player().problems())
                if (juce::String::fromUTF8 (p.c_str()).contains (file.getFileName()))
                    studio.setMessage ("Sample did not load: " + juce::String::fromUTF8 (p.c_str()));
        }
        else if (spec.startsWith ("plugin:"))
        {
            const juce::File file (spec.fromFirstOccurrenceOf ("plugin:", false, false));
            if (engine::isDetectedOnlyPluginFormat (file))
            {
                studio.setMessage (file.getFileName() + ": AAX hosting is unavailable in Mr Music Studio.");
                return model::invalidId;
            }
            const auto* entry = studio.pluginCatalog().find (file.getFullPathName());
            const auto stableId = entry != nullptr ? entry->stableId : juce::String();
            const auto name = entry != nullptr && entry->name.isNotEmpty() ? entry->name : file.getFileNameWithoutExtension();
            if (studio.isSafeModeThirdParty())
            {
                studio.setMessage ("Safe Recovery Mode is active. Re-enable third-party plugins first.");
                return model::invalidId;
            }
            if (studio.pluginPolicy().isQuarantined (file.getFullPathName(), stableId))
            {
                studio.setMessage (name + " is quarantined. Retest or restore it in Setup > Third-party plugins.");
                return model::invalidId;
            }
            if (studio.pluginPolicy().isDisabled (file.getFullPathName(), stableId))
            {
                studio.setMessage (name + " is disabled in Setup > Third-party plugins.");
                return model::invalidId;
            }
            id = song.addInstrument (name.toStdString(), model::InstrumentKind::plugin, file.getFullPathName().toStdString());
            const auto problems = studio.player().problems();
            for (const auto& p : problems)
                if (const auto text = juce::String::fromUTF8 (p.c_str()); text.startsWith (file.getFileNameWithoutExtension()) || text.startsWith (name))
                    studio.setMessage ("Plugin did not load: " + text);
        }
        else if (spec.startsWith ("gm:"))
        {
            const auto parts = juce::StringArray::fromTokens (spec.fromFirstOccurrenceOf ("gm:", false, false), ":", {});
            const auto bank = parts[0].getIntValue() == model::gm::drumBank ? model::gm::drumBank : 0;
            const auto program = juce::jlimit (0, 127, parts[1].getIntValue());
            id = song.addInstrument (model::gm::soundName (bank, program), model::InstrumentKind::soundfont);
            auto* inst = song.findInstrument (id);
            inst->bank = bank;
            inst->program = program;
            song.changed();
            if (std::string error; ! engine::soundFontAvailable ({}, error))
                studio.setMessage ("General MIDI sounds are not available (" + juce::String (error)
                                   + "). Put a .sf2 SoundFont in Music/Music Studio/Sounds.");
        }
        else if (spec.startsWith ("mr:"))
        {
            const auto familyId = spec.fromFirstOccurrenceOf ("mr:", false, false).toStdString();
            const auto* def = model::instruments::findLeadByFamily (familyId);
            const std::string name = def != nullptr ? std::string (def->displayName) : familyId;
            id = song.addInstrument (name, model::InstrumentKind::mrInstrument);
            if (auto* inst = song.findInstrument (id))
            {
                inst->preset = familyId;
                inst->mrInstrument = model::instruments::defaultStateForFamily (familyId);
                if (def != nullptr)
                    inst->colour = def->colour;
            }
            song.changed();
        }
        else if (spec.startsWith ("drummer:"))
        {
            id = song.addInstrument (instrumentBrand::drummer, model::InstrumentKind::drummer);
            song.findInstrument (id)->drummer = model::drummer::makeKit (spec.fromFirstOccurrenceOf ("drummer:", false, false).toStdString());
            song.changed();
            for (const auto& p : studio.player().problems())
                if (const auto text = juce::String::fromUTF8 (p.c_str()); text.startsWith (instrumentBrand::drummer))
                {
                    studio.setMessage (text);
                    break;
                }
        }
        else if (spec.startsWith ("plucked:"))
        {
            const auto preset = spec.fromFirstOccurrenceOf ("plucked:", false, false).toStdString();
            std::string name = "Plucked Strings";
            for (const auto& pr : dsp::plucked::presets())
                if (preset == pr.id) { name = pr.name; break; }
            id = song.addInstrument (name, model::InstrumentKind::plucked);
            if (auto* inst = song.findInstrument (id))
            {
                const auto p = dsp::plucked::presetParams (preset);
                inst->preset = preset;
                inst->plucked = { p.excitationPosition, p.damping, p.velocityResponse, p.tuningCents, p.release, p.bodyResonance };
            }
            song.changed();
        }
        else if (spec.startsWith ("synth:"))
        {
            const auto preset = spec.fromFirstOccurrenceOf ("synth:", false, false);
            const auto* known = model::synth::findPreset (preset.toStdString());
            const juce::String name = preset == "bass" ? juce::String ("Bass synth") : known != nullptr ? juce::String (known->name) : juce::String ("Keys");
            id = song.addInstrument (name.toStdString(), model::InstrumentKind::synth);
            song.findInstrument (id)->preset = preset.toStdString();
            song.changed();
        }
        else if (const auto styled = model::instrumentKindFromString (spec.upToFirstOccurrenceOf (":", false, false).toStdString());
                 styled && model::drums::hasStyles (*styled) && spec.containsChar (':'))
        {
            // "kick:808", "tom:cowbell": a built-in drum in a style (ADR-0095, ADR-0096).
            const auto styleId = spec.fromFirstOccurrenceOf (":", false, false).toStdString();
            const auto* style = model::drums::findStyle (*styled, styleId);
            using K = model::InstrumentKind;
            const std::string base = *styled == K::kick ? "Kick" : *styled == K::snare ? "Snare" : *styled == K::hat ? "Closed hat"
                                   : *styled == K::openHat ? "Open hat" : "Tom";
            const std::string name = style == nullptr || styleId == "standard" ? base
                                   : *styled == K::tom ? std::string (style->name) : base + " (" + style->name + ")";
            id = song.addInstrument (name, *styled);
            song.findInstrument (id)->preset = style != nullptr ? styleId : "standard";
            song.changed();
        }
        else if (const auto kind = model::instrumentKindFromString (spec.toStdString()))
        {
            static const std::map<model::InstrumentKind, const char*> names {
                { model::InstrumentKind::kick, "Kick" }, { model::InstrumentKind::snare, "Snare" },
                { model::InstrumentKind::clap, "Clap" }, { model::InstrumentKind::hat, "Closed hat" },
                { model::InstrumentKind::openHat, "Open hat" }, { model::InstrumentKind::tom, "Tom" } };
            const auto it = names.find (*kind);
            id = song.addInstrument (it != names.end() ? it->second : "Drum", *kind);
        }
        if (id != model::invalidId)
            studio.autoChainNewChannels (mixerBefore);   // its role's chain and bus (ADR-0093)
        return id;
    }

    std::optional<model::Instrument> probe (const juce::String& spec)
    {
        model::Instrument inst;
        if (spec.startsWith ("sample:"))
        {
            inst.kind = model::InstrumentKind::sampler;
            inst.name = juce::File (spec.fromFirstOccurrenceOf ("sample:", false, false)).getFileNameWithoutExtension().toStdString();
        }
        else if (spec.startsWith ("plugin:"))
        {
            inst.kind = model::InstrumentKind::plugin;
            inst.name = juce::File (spec.fromFirstOccurrenceOf ("plugin:", false, false)).getFileNameWithoutExtension().toStdString();
        }
        else if (spec.startsWith ("gm:"))
        {
            const auto parts = juce::StringArray::fromTokens (spec.fromFirstOccurrenceOf ("gm:", false, false), ":", {});
            inst.kind = model::InstrumentKind::soundfont;
            inst.bank = parts[0].getIntValue() == model::gm::drumBank ? model::gm::drumBank : 0;
            inst.program = juce::jlimit (0, 127, parts[1].getIntValue());
            inst.name = model::gm::soundName (inst.bank, inst.program);
        }
        else if (spec.startsWith ("mr:"))
        {
            const auto familyId = spec.fromFirstOccurrenceOf ("mr:", false, false).toStdString();
            inst.kind = model::InstrumentKind::mrInstrument;
            inst.preset = familyId;
            inst.mrInstrument = model::instruments::defaultStateForFamily (familyId);
            const auto* def = model::instruments::findLeadByFamily (familyId);
            inst.name = def != nullptr ? std::string (def->displayName) : familyId;
        }
        else if (spec.startsWith ("drummer:"))
        {
            inst.kind = model::InstrumentKind::drummer;
            inst.name = instrumentBrand::drummer;
            inst.drummer = model::drummer::makeKit (spec.fromFirstOccurrenceOf ("drummer:", false, false).toStdString());
        }
        else if (spec.startsWith ("plucked:"))
        {
            inst.kind = model::InstrumentKind::plucked;
            inst.preset = spec.fromFirstOccurrenceOf ("plucked:", false, false).toStdString();
            inst.name = "Plucked Strings";
            for (const auto& pr : dsp::plucked::presets())
                if (inst.preset == pr.id) { inst.name = pr.name; break; }
        }
        else if (spec.startsWith ("synth:"))
        {
            inst.kind = model::InstrumentKind::synth;
            inst.preset = spec.fromFirstOccurrenceOf ("synth:", false, false).toStdString();
            const auto* known = model::synth::findPreset (inst.preset);
            inst.name = inst.preset == "bass" ? std::string ("Bass synth") : known != nullptr ? std::string (known->name) : std::string ("Keys");
        }
        else if (const auto kind = model::instrumentKindFromString (spec.upToFirstOccurrenceOf (":", false, false).toStdString()))
        {
            inst.kind = *kind;
            inst.name = spec.toStdString();
        }
        else
            return std::nullopt;
        return inst;
    }
}
