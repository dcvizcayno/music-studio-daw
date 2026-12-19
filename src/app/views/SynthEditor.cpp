#include "SynthEditor.h"
#include "InstrumentBrand.h"

#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace sy = model::synth;

    namespace
    {
        juce::String valueText (const sy::Param& p, double v)
        {
            const juce::String unit (p.unit);
            if (unit == "Hz")
                return v >= 1000.0 ? juce::String (v / 1000.0, v >= 10000.0 ? 1 : 2) + " kHz" : juce::String (v, v < 10.0 ? 2 : 0) + " Hz";
            if (unit == "s")
                return v < 1.0 ? juce::String (juce::roundToInt (v * 1000.0)) + " ms" : juce::String (v, 2) + " s";
            if (unit == "%")
                return juce::String (juce::roundToInt (v * 100.0)) + "%";
            if (unit == "st")
                return (v > 0.0 ? "+" : "") + juce::String (juce::roundToInt (v)) + " st";
            if (unit == "ct")
                return (v > 0.05 ? "+" : "") + juce::String (v, 1) + " ct";
            if (p.kind == sy::ParamKind::steps)
                return juce::String (juce::roundToInt (v));
            return juce::String (v, 2);
        }

        juce::Path waveIcon (int index, bool lfo)
        {
            if (lfo)
            {
                switch (index)
                {
                    case 0: return icons::sine();
                    case 1: return icons::triangle();
                    case 2: return icons::square();
                    default: return icons::saw();
                }
            }
            switch (index)
            {
                case 0: return icons::saw();
                case 1: return icons::square();
                case 2: return icons::triangle();
                case 3: return icons::sine();
                default: return icons::noise();
            }
        }

        bool iconChoice (const sy::Param& p) { return juce::String (p.id).endsWith ("Wave"); }
        int choiceWidth (const sy::Param& p)
        {
            if (iconChoice (p))
                return static_cast<int> (p.choices.size()) * 30;
            int widest = 0;
            for (const auto* c : p.choices)
                widest = std::max (widest, juce::GlyphArrangement::getStringWidthInt (font (type::body), c));
            return static_cast<int> (p.choices.size()) * std::max (52, widest + 20);
        }

        const std::vector<std::vector<const char*>>& rows()
        {
            static const std::vector<std::vector<const char*>> r {
                { "Oscillator 1", "Oscillator 2", "Mix", "Output" },
                { "Filter", "Filter envelope", "Unison" },
                { "Volume envelope", "LFO" } };
            return r;
        }
    }

    // =================================================================================
    struct SynthEditor::Cell final : public juce::Component
    {
        Cell (SynthEditor& o, const sy::Param& p) : owner (o), param (p), knob (p.min, p.max, sy::get (o.patch(), p))
        {
            if (param.kind == sy::ParamKind::steps)
                knob.setRange (param.min, param.max, 1.0);
            if (param.logarithmic && param.min > 0.0f)
                knob.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (param.min) * param.max));
            knob.setTooltip (juce::String (param.section) + ": " + param.name + " (double-click returns to the preset's value)");
            knob.onDragStart = [this] { dragging = true; first = true; };
            knob.onDragEnd = [this] { dragging = false; };
            knob.onValueChange = [this]
            {
                owner.edit (param, static_cast<float> (knob.getValue()), ! dragging || first);
                first = false;
                repaint();
            };
            addAndMakeVisible (knob);
        }

        void setValue (float v, float presetValue)
        {
            knob.setDoubleClickReturnValue (true, presetValue);
            if (! knob.isMouseButtonDown())
                knob.setValue (v, juce::dontSendNotification);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds();
            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::medium));
            g.drawText (param.name, r.removeFromTop (16), juce::Justification::centred, true);
            g.setColour (colour::text);
            g.setFont (monoFont (type::caption));
            g.drawText (valueText (param, knob.getValue()), r.removeFromBottom (16), juce::Justification::centred, true);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            r.removeFromTop (16);
            r.removeFromBottom (16);
            knob.setBounds (r.withSizeKeepingCentre (42, 42));
        }

        SynthEditor& owner;
        const sy::Param& param;
        Knob knob;
        bool dragging = false, first = false;
    };

    // =================================================================================
    SynthEditor::SynthEditor (Studio& s, model::Id id) : studio (s), instrumentId (id)
    {
        for (const auto& row : rows())
            for (const auto* name : row)
            {
                Section section;
                section.name = name;
                for (const auto& p : sy::params())
                    if (juce::String (p.section) == name)
                        (p.kind == sy::ParamKind::choice ? section.choices : section.knobs).push_back (&p);
                sections.push_back (section);
            }

        for (const auto& section : sections)
        {
            for (const auto* p : section.knobs)
                addAndMakeVisible (cells.add (new Cell (*this, *p)));
            for (const auto* p : section.choices)
            {
                std::vector<Segmented::Item> items;
                for (size_t i = 0; i < p->choices.size(); ++i)
                    items.push_back ({ p->choices[i], iconChoice (*p) ? waveIcon (static_cast<int> (i), juce::String (p->id) == "lfoWave") : juce::Path(),
                                       juce::String (p->section) + ": " + p->choices[i] });
                auto* control = choiceControls.add (new Segmented (std::move (items)));
                control->setCompact (iconChoice (*p));
                control->onChange = [this, p] (int index) { edit (*p, static_cast<float> (index), true); };
                choiceParams.push_back (p);
                addAndMakeVisible (control);
            }
        }

        int item = 1;
        for (const auto& preset : sy::presets())
            presetBox.addItem (preset.name, item++);
        presetBox.setTooltip ("Starting sounds: the four originals, then plucks, supersaws, basses, strings, brass, a bell and a soft lead");
        presetBox.onChange = [this] { choosePreset (presetBox.getSelectedId() - 1); };
        addAndMakeVisible (presetBox);
        resetButton.setTooltip ("Back to the preset exactly as it ships (Ctrl+Z undoes it)");
        resetButton.onClick = [this]
        {
            if (const auto* inst = instrument(); inst != nullptr && inst->synth)
            {
                studio.checkpoint();
                studio.project().findInstrument (instrumentId)->synth.reset();
                studio.changed();
            }
        };
        addAndMakeVisible (resetButton);

        layoutSections();
        studio.addListener (this);
        refresh();
    }

    SynthEditor::~SynthEditor()
    {
        studio.removeListener (this);
    }

    void SynthEditor::open (Studio& studio, model::Id instrument, juce::Component& anchor)
    {
        const auto* inst = studio.project().findInstrument (instrument);
        if (inst == nullptr || inst->kind != model::InstrumentKind::synth)
            return;
        auto editor = std::make_unique<SynthEditor> (studio, instrument);
        auto* top = anchor.getTopLevelComponent();
        juce::CallOutBox::launchAsynchronously (std::move (editor), top->getLocalArea (&anchor, anchor.getLocalBounds()), top);
    }

    const model::Instrument* SynthEditor::instrument() const { return studio.project().findInstrument (instrumentId); }

    sy::Patch SynthEditor::patch() const
    {
        const auto* inst = instrument();
        return inst != nullptr ? model::synthPatchOf (*inst) : sy::Patch {};
    }

    void SynthEditor::edit (const sy::Param& p, float value, bool checkpoint)
    {
        auto* inst = studio.project().findInstrument (instrumentId);
        if (inst == nullptr)
            return;
        auto next = model::synthPatchOf (*inst);
        sy::set (next, p, value);
        if (inst->synth && next == *inst->synth)
            return;
        if (checkpoint)
            studio.checkpoint();
        inst = studio.project().findInstrument (instrumentId);
        inst->synth = next;   // from the first edit on, the song carries its own copy of the sound
        studio.changed();
    }

    void SynthEditor::choosePreset (int index)
    {
        const auto list = sy::presets();
        auto* inst = studio.project().findInstrument (instrumentId);
        if (inst == nullptr || index < 0 || index >= static_cast<int> (list.size()))
            return;
        if (inst->preset == list[static_cast<size_t> (index)].id && ! inst->synth)
            return;
        studio.checkpoint();
        inst = studio.project().findInstrument (instrumentId);
        inst->preset = list[static_cast<size_t> (index)].id;
        inst->synth.reset();
        studio.changed();
        studio.setMessage (juce::String (list[static_cast<size_t> (index)].name) + ": " + list[static_cast<size_t> (index)].about);
    }

    void SynthEditor::refresh()
    {
        const auto* inst = instrument();
        if (inst == nullptr)
            return;
        const auto now = model::synthPatchOf (*inst);
        const auto shipped = sy::presetPatch (inst->preset);
        for (auto* c : cells)
            c->setValue (sy::get (now, c->param), sy::get (shipped, c->param));
        for (size_t i = 0; i < choiceParams.size(); ++i)
            choiceControls[static_cast<int> (i)]->setSelected (static_cast<int> (std::lround (sy::get (now, *choiceParams[i]))));
        const auto list = sy::presets();
        for (size_t i = 0; i < list.size(); ++i)
            if (inst->preset == list[i].id)
                presetBox.setSelectedId (static_cast<int> (i) + 1, juce::dontSendNotification);
        resetButton.setEnabled (inst->synth.has_value());
        repaint();
    }

    // ---------------------------------------------------------------------------------
    void SynthEditor::layoutSections()
    {
        int y = headerHeight + pad / 2, width = 0;
        size_t index = 0;
        for (const auto& row : rows())
        {
            int x = pad, rowHeight = 0;
            for (size_t k = 0; k < row.size(); ++k, ++index)
            {
                auto& s = sections[index];
                int choices = 0;
                for (const auto* p : s.choices)
                    choices += choiceWidth (*p) + (choices > 0 ? gap : 0);
                const auto w = std::max ({ static_cast<int> (s.knobs.size()) * cellWidth, choices, 120 }) + 16;
                const auto h = sectionTitle + (s.choices.empty() ? 0 : choiceRow) + cellHeight + 10;
                s.bounds = { x, y, w, h };
                x += w + gap;
                rowHeight = std::max (rowHeight, h);
            }
            width = std::max (width, x - gap + pad);
            y += rowHeight + gap;
        }
        setSize (std::max (width, 560), y - gap + pad);
    }

    void SynthEditor::resized()
    {
        auto header = getLocalBounds().reduced (pad, 12).removeFromTop (headerHeight - 16);
        resetButton.setBounds (header.removeFromRight (70).withSizeKeepingCentre (70, size::controlHeight));
        header.removeFromRight (gap);
        presetBox.setBounds (header.removeFromRight (170).withSizeKeepingCentre (170, size::controlHeight));

        int cell = 0, choice = 0;
        for (auto& s : sections)
        {
            auto r = s.bounds.reduced (8, 0);
            r.removeFromTop (sectionTitle);
            if (! s.choices.empty())
            {
                auto row = r.removeFromTop (choiceRow).withTrimmedBottom (6);
                for (const auto* p : s.choices)
                {
                    choiceControls[choice++]->setBounds (row.removeFromLeft (choiceWidth (*p)));
                    row.removeFromLeft (gap);
                }
            }
            for (size_t k = 0; k < s.knobs.size(); ++k)
                cells[cell++]->setBounds (r.removeFromLeft (cellWidth).withHeight (cellHeight));
        }
    }

    void SynthEditor::paintEnvelope (juce::Graphics& g, juce::Rectangle<float> box, float a, float d, float s, float r, bool exponential) const
    {
        // Times on a compressed axis so a 10 ms attack and a 2 s release both stay readable.
        auto w = [] (float t) { return std::sqrt (std::max (0.0f, t)) + 0.05f; };
        const auto total = w (a) + w (d) + 0.6f + w (r);
        const auto sx = box.getWidth() / total;
        const auto x0 = box.getX(), base = box.getBottom(), top = box.getY();
        const auto xa = x0 + w (a) * sx, xd = xa + w (d) * sx, xs = xd + 0.6f * sx, xr = xs + w (r) * sx;
        const auto ys = base - s * box.getHeight();
        juce::Path p;
        p.startNewSubPath (x0, base);
        p.lineTo (xa, top);
        if (exponential)
            p.quadraticTo (xa + (xd - xa) * 0.2f, ys, xd, ys);
        else
            p.lineTo (xd, ys);
        p.lineTo (xs, ys);
        if (exponential)
            p.quadraticTo (xs + (xr - xs) * 0.2f, base, xr, base);
        else
            p.lineTo (xr, base);
        g.setColour (colour::accent);
        g.strokePath (p, juce::PathStrokeType (1.5f));
    }

    void SynthEditor::paint (juce::Graphics& g)
    {
        // Opaque in a call-out too: the call-out's own background lets the view behind show through.
        g.setColour (colour::raised);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), size::radius);
        if (findParentComponentOfClass<juce::CallOutBox>() == nullptr)
        {
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), size::radius, 1.0f);
        }
        const auto* inst = instrument();
        auto header = getLocalBounds().reduced (pad, 12).removeFromTop (headerHeight - 16);
        header.removeFromRight (70 + gap + 170 + gap);
        g.setColour (colour::text);
        g.setFont (displayFont (22.0f));
        g.drawText (instrumentBrand::poly, header.removeFromTop (24), juce::Justification::centredLeft, true);
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        const auto* preset = inst != nullptr ? sy::findPreset (inst->preset) : nullptr;
        g.drawText (inst == nullptr ? juce::String()
                                    : juce::String::fromUTF8 (inst->name.c_str()) + "  " + (preset != nullptr ? juce::String (preset->name) : juce::String ("Keys"))
                                          + (inst->synth ? " (edited)" : ""),
                    header, juce::Justification::centredLeft, true);

        const auto now = patch();
        for (const auto& s : sections)
        {
            const auto box = s.bounds.toFloat();
            g.setColour (colour::panel.withAlpha (0.6f));
            g.fillRoundedRectangle (box, size::radius);
            g.setColour (colour::line);
            g.drawRoundedRectangle (box.reduced (0.5f), size::radius, 1.0f);
            auto title = s.bounds.reduced (8, 0).removeFromTop (sectionTitle);
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText (s.name.toUpperCase(), title, juce::Justification::centredLeft, true);
            const auto curve = title.removeFromRight (90).reduced (0, 4).toFloat();
            if (s.name == "Volume envelope")
                paintEnvelope (g, curve, now.attack, now.decay, now.sustain, now.release, false);
            else if (s.name == "Filter envelope")
                paintEnvelope (g, curve, now.filterAttack, now.filterDecay, now.filterSustain, now.filterRelease, true);
        }
    }
}
