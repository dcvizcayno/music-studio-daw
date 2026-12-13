#include "StageTemplates.h"

#include <ms/model/Roles.h>

#include <cmath>

namespace ms::app::stageTemplates
{
    juce::String toJson (const model::stage::Template& t)
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("format", "msstage");
        root->setProperty ("version", 1);
        root->setProperty ("name", juce::String::fromUTF8 (t.name.c_str()));
        juce::Array<juce::var> places;
        for (const auto& p : t.places)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("role", juce::String::fromUTF8 (p.role.c_str()));
            o->setProperty ("angle", std::round (p.place.angle * 1000.0f) / 1000.0f);
            o->setProperty ("depth", std::round (p.place.depth * 1000.0f) / 1000.0f);
            places.add (juce::var (o));
        }
        root->setProperty ("places", places);
        return juce::JSON::toString (juce::var (root));
    }

    bool fromJson (const juce::String& text, model::stage::Template& out)
    {
        juce::var root;
        if (juce::JSON::parse (text, root).failed() || ! root.isObject() || root["format"].toString() != "msstage")
            return false;
        out = {};
        out.name = root["name"].toString().trim().toStdString();
        if (auto* places = root["places"].getArray())
            for (const auto& v : *places)
            {
                const auto role = v["role"].toString().toStdString();
                const auto angle = static_cast<float> (static_cast<double> (v["angle"]));
                const auto depth = static_cast<float> (static_cast<double> (v["depth"]));
                if (! model::roles::fromId (role) || ! std::isfinite (angle) || ! std::isfinite (depth)
                    || angle < -1.0f || angle > 1.0f || depth < 0.0f || depth > 1.0f)
                    continue;
                out.places.push_back ({ role, { angle, depth } });
            }
        return ! out.name.empty();
    }

    juce::Array<juce::File> list (const juce::File& folder)
    {
        auto files = folder.findChildFiles (juce::File::findFiles, false, juce::String ("*") + extension);
        std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
        {
            return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension()) < 0;
        });
        return files;
    }

    juce::File fileFor (const juce::File& folder, const juce::String& name)
    {
        return folder.getChildFile (juce::File::createLegalFileName (name.trim()) + extension);
    }

    juce::Result save (const juce::File& folder, const model::stage::Template& t)
    {
        const auto name = juce::String::fromUTF8 (t.name.c_str()).trim();
        if (name.isEmpty() || name.equalsIgnoreCase ("Default"))
            return juce::Result::fail ("Pick a name other than Default");
        if (! folder.createDirectory())
            return juce::Result::fail ("Cannot make the folder " + folder.getFullPathName());
        if (! fileFor (folder, name).replaceWithText (toJson (t)))
            return juce::Result::fail ("Cannot write " + fileFor (folder, name).getFullPathName());
        return juce::Result::ok();
    }

    bool load (const juce::File& file, model::stage::Template& out)
    {
        return file.existsAsFile() && fromJson (file.loadFileAsString(), out);
    }

    juce::String freeName (const juce::File& folder, const juce::String& wanted)
    {
        auto base = wanted.trim();
        if (base.isEmpty())
            base = "Stage";
        auto taken = [&folder] (const juce::String& n) { return n.equalsIgnoreCase ("Default") || fileFor (folder, n).exists(); };
        if (! taken (base))
            return base;
        // "Live 2" stays a family with "Live": count up from the number it already has.
        auto stem = base;
        int n = 2;
        if (const auto last = base.fromLastOccurrenceOf (" ", false, false); last.containsOnly ("0123456789") && last.isNotEmpty())
        {
            stem = base.upToLastOccurrenceOf (" ", false, false);
            n = last.getIntValue() + 1;
        }
        while (taken (stem + " " + juce::String (n)))
            ++n;
        return stem + " " + juce::String (n);
    }

    juce::File duplicate (const juce::File& folder, const juce::File& file)
    {
        model::stage::Template t;
        if (! load (file, t))
            return {};
        t.name = freeName (folder, juce::String::fromUTF8 (t.name.c_str())).toStdString();
        return save (folder, t).wasOk() ? fileFor (folder, juce::String::fromUTF8 (t.name.c_str())) : juce::File();
    }
}
