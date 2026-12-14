#include "EffectPicker.h"

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int pad = 12;
        constexpr int rowHeight = 40;
        constexpr int width = 320;
    }

    std::vector<dsp::EffectType> EffectPicker::matching (const juce::String& query)
    {
        const auto words = juce::StringArray::fromTokens (query.trim().toLowerCase(), " ", "");
        std::vector<dsp::EffectType> starts, contains;
        for (const auto t : dsp::allEffectTypes)
        {
            const auto name = juce::String (dsp::displayName (t)).toLowerCase();
            const auto text = name + " " + juce::String (dsp::toString (t)).toLowerCase() + " " + juce::String (dsp::describe (t)).toLowerCase();
            bool all = true;
            for (const auto& w : words)
                all = all && (w.isEmpty() || text.contains (w));
            if (! all)
                continue;
            (words.size() > 0 && name.startsWith (words[0]) ? starts : contains).push_back (t);
        }
        starts.insert (starts.end(), contains.begin(), contains.end());
        return starts;
    }

    EffectPicker::EffectPicker (std::function<void (Choice)> pickCallback, const engine::PluginCatalog* plugins,
                                const engine::PluginPolicy* policy)
        : onPick (std::move (pickCallback)), catalog (plugins), pluginPolicy (policy)
    {
        search.setTextToShowWhenEmpty ("Search effects", colour::textFaint);
        search.setFont (font (type::body));
        search.setIndents (10, 7);
        search.onTextChange = [this] { refilter(); };
        search.onReturnKey = [this] { pick (selected); };
        search.addKeyListener (this);
        addAndMakeVisible (search);
        refilter();
        // Room for every built-in effect, the most plugin rows, and the file row.
        const auto pluginRows = std::min (maxPluginRows, pluginMatches);
        const auto rows = static_cast<int> (dsp::allEffectTypes.size()) + pluginRows + 1;
        setSize (width, pad * 2 + size::controlHeight + space::sm + rows * rowHeight);
    }

    EffectPicker::~EffectPicker()
    {
        search.removeKeyListener (this);
    }

    void EffectPicker::open (juce::Component& anchor, juce::Rectangle<int> areaInAnchor, std::function<void (Choice)> onPick,
                             const engine::PluginCatalog* plugins, const engine::PluginPolicy* policy)
    {
        auto* top = anchor.getTopLevelComponent();
        auto picker = std::make_unique<EffectPicker> (std::move (onPick), plugins, policy);
        auto* raw = picker.get();
        juce::CallOutBox::launchAsynchronously (std::move (picker), top->getLocalArea (&anchor, areaInAnchor), top);
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<EffectPicker> (raw)]
        {
            if (safe != nullptr)
                safe->search.grabKeyboardFocus();
        });
    }

    void EffectPicker::refilter()
    {
        shown = matching (search.getText());
        shownPlugins.clear();
        pluginMatches = 0;
        if (catalog != nullptr)
        {
            const auto found = catalog->search (search.getText(), false);
            for (const auto* e : found)
            {
                if (pluginPolicy != nullptr && ! pluginPolicy->isVisibleInPickers (e->path, e->stableId))
                    continue;
                ++pluginMatches;
                if (static_cast<int> (shownPlugins.size()) < maxPluginRows)
                    shownPlugins.push_back (*e);
            }
        }
        selected = std::clamp (selected, 0, std::max (0, rowCount() - 1));
        if (! shown.empty() && selected >= static_cast<int> (shown.size()))
            selected = 0;
        repaint();
    }

    bool EffectPicker::keyPressed (const juce::KeyPress& key, juce::Component*)
    {
        if (key == juce::KeyPress::downKey) { selected = std::min (selected + 1, rowCount() - 1); repaint(); return true; }
        if (key == juce::KeyPress::upKey)   { selected = std::max (selected - 1, 0); repaint(); return true; }
        if (key == juce::KeyPress::escapeKey)
        {
            if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
                box->dismiss();
            return true;
        }
        return false;
    }

    void EffectPicker::pick (int row)
    {
        if (done || row < 0 || row >= rowCount())
            return;
        done = true;
        Choice c;
        const auto builtIns = static_cast<int> (shown.size());
        if (row < builtIns)
            c.builtIn = shown[static_cast<size_t> (row)];
        else if (row < builtIns + static_cast<int> (shownPlugins.size()))
            c.pluginPath = shownPlugins[static_cast<size_t> (row - builtIns)].path;
        auto callback = onPick;
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
        if (callback)
            juce::MessageManager::callAsync ([callback, c] { callback (c); });
    }

    juce::Rectangle<int> EffectPicker::rowBounds (int row) const
    {
        return { pad, pad + size::controlHeight + space::sm + row * rowHeight, getWidth() - pad * 2, rowHeight };
    }

    int EffectPicker::rowAt (juce::Point<int> p) const
    {
        for (int i = 0; i < rowCount(); ++i)
            if (rowBounds (i).contains (p))
                return i;
        return -1;
    }

    void EffectPicker::mouseMove (const juce::MouseEvent& e)
    {
        const auto row = rowAt (e.getPosition());
        if (row != hover) { hover = row; repaint(); }
    }

    void EffectPicker::mouseExit (const juce::MouseEvent&) { hover = -1; repaint(); }

    void EffectPicker::mouseUp (const juce::MouseEvent& e)
    {
        if (const auto row = rowAt (e.getPosition()); row >= 0)
            pick (row);
    }

    void EffectPicker::resized()
    {
        search.setBounds (pad, pad, getWidth() - pad * 2, size::controlHeight);
    }

    void EffectPicker::paint (juce::Graphics& g)
    {
        if (findParentComponentOfClass<juce::CallOutBox>() == nullptr)
        {
            g.setColour (colour::raised);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), size::radius);
        }
        for (int i = 0; i < rowCount(); ++i)
        {
            auto r = rowBounds (i);
            if (i == selected || i == hover)
            {
                g.setColour (i == selected ? colour::accentSoft : colour::controlHover);
                g.fillRoundedRectangle (r.toFloat(), size::radiusSmall);
            }
            r = r.reduced (space::sm, 4);
            const auto builtIns = static_cast<int> (shown.size());
            const auto title = [&g, &r] (const juce::String& text)
            {
                g.setColour (colour::text);
                g.setFont (font (type::body, Weight::medium));
                g.drawText (text, r.removeFromTop (17), juce::Justification::centredLeft, true);
                g.setColour (colour::textDim);
                g.setFont (font (type::caption));
            };
            if (i < builtIns)
            {
                const auto t = shown[static_cast<size_t> (i)];
                title (dsp::displayName (t));
                g.drawText (dsp::describe (t), r, juce::Justification::centredLeft, true);
            }
            else if (i < builtIns + static_cast<int> (shownPlugins.size()))
            {
                const auto& e = shownPlugins[static_cast<size_t> (i - builtIns)];
                title (e.name);
                g.drawText ((e.vendor.isNotEmpty() ? e.vendor + juce::String::fromUTF8 (" \xc2\xb7 ") : juce::String()) + e.format + " plugin",
                            r, juce::Justification::centredLeft, true);
            }
            else
            {
                title ("Plugin file...");
                const auto more = pluginMatches - static_cast<int> (shownPlugins.size());
                g.drawText (more > 0 ? juce::String (more) + " more plugins match: type to narrow, or browse for a file"
                                     : shown.empty() && shownPlugins.empty() ? "Nothing matches. Browse for a VST3, CLAP, AU or LV2 file"
                                                                             : "Browse for a VST3, CLAP, AU or LV2 file",
                            r, juce::Justification::centredLeft, true);
            }
        }
    }
}
