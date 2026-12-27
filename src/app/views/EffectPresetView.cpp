#include "EffectPresetView.h"

#include "../EffectPresets.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrAutoPitch.h>
#include <ms/dsp/MrToneEq.h>
#include <ms/dsp/StudioEq.h>
#include <ms/dsp/StudioEqPresets.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace eq = dsp::studioEq;

    namespace
    {
        constexpr int headerHeight = 96, footerHeight = 44;

        std::vector<ui::Segmented::Item> groupItems (const std::vector<juce::String>& groups)
        {
            std::vector<ui::Segmented::Item> items;
            for (const auto& g : groups)
                items.push_back ({ g, {}, g == "All" ? "Every preset" : g == "Yours" ? "Presets you saved" : "Presets for the " + g.toLowerCase() });
            return items;
        }

        float valueOf (const model::Effect& e, const dsp::ParamSpec& s)
        {
            const auto it = e.params.find (s.id);
            return it != e.params.end() ? it->second : s.defaultValue;
        }
    }

    EffectPresetView::EffectPresetView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        const auto* e = effect();
        fxType = e != nullptr ? dsp::effectTypeFromString (e->type).value_or (dsp::EffectType::studioEq) : dsp::EffectType::studioEq;
        groups.push_back ("All");
        if (fxType == dsp::EffectType::studioEq)
            for (const auto& g : eq::presetGroups())
                groups.push_back (juce::String::fromUTF8 (g.c_str()));
        for (const auto& p : dsp::builtInPresets (fxType))
            if (const auto g = juce::String::fromUTF8 (p.group.c_str()); std::find (groups.begin(), groups.end(), g) == groups.end())
                groups.push_back (g);
        groups.push_back ("Yours");
        groupBar = std::make_unique<ui::Segmented> (groupItems (groups));
        groupBar->setSelected (0);
        groupBar->onChange = [this] (int) { firstRow = 0; filter(); };
        addChildComponent (*groupBar);
        for (int i = 0; i < static_cast<int> (groups.size()); ++i)
            groupBox.addItem (groups[static_cast<size_t> (i)], i + 1);
        groupBox.setSelectedItemIndex (0, juce::dontSendNotification);
        groupBox.setTooltip ("Which group of presets to show");
        groupBox.onChange = [this] { firstRow = 0; filter(); };
        addChildComponent (groupBox);
        (groupsInBox() ? static_cast<juce::Component&> (groupBox) : *groupBar).setVisible (true);

        search.setTextToShowWhenEmpty ("Search presets", colour::textFaint);
        search.setTooltip ("Finds presets by name, group or description");
        search.onTextChange = [this] { firstRow = 0; filter(); };
        search.onEscapeKey = [this] { search.clear(); filter(); };
        addAndMakeVisible (search);

        hearOnHover.setToggleState (true, juce::dontSendNotification);
        hearOnHover.setTooltip ("Plays a preset on the effect while the pointer rests on its card; moving off puts your settings back");
        hearOnHover.onClick = [this] { if (! hearOnHover.getToggleState()) preview (-1); };
        addAndMakeVisible (hearOnHover);

        saveButton.setTooltip ("Keeps the effect's current settings as a preset you can use in any song");
        saveButton.onClick = [this] { askToSave(); };
        addAndMakeVisible (saveButton);

        studio.addListener (this);
        reload();
        setSize (width, height);
    }

    EffectPresetView::~EffectPresetView()
    {
        preview (-1);
        studio.removeListener (this);
    }

    namespace
    {
        /** Floating, resizable top-level window for the built-in effect preset browser (ADR-0124).
            Avoids clipping inside small effect editors (such as MrTone EQ or Compressor) and lets
            the user resize the grid freely while auditioning presets. */
        class PresetWindow final : public juce::DocumentWindow
        {
        public:
            PresetWindow (model::Id id, const juce::String& title, std::unique_ptr<EffectPresetView> content)
                : juce::DocumentWindow (title, colour::panel, juce::DocumentWindow::closeButton), effectId (id)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (content.release(), true);
                setResizable (true, false);
                setResizeLimits (EffectPresetView::minWidth, EffectPresetView::minHeight, 1600, 1200);
                setAlwaysOnTop (true);
            }

            void closeButtonPressed() override;
            const model::Id effectId;
        };

        std::map<model::Id, std::unique_ptr<PresetWindow>>& presetWindows()
        {
            static std::map<model::Id, std::unique_ptr<PresetWindow>> w;
            return w;
        }

        void closePresetLater (model::Id id)
        {
            auto& all = presetWindows();
            const auto it = all.find (id);
            if (it == all.end())
                return;
            auto owned = std::shared_ptr<PresetWindow> (it->second.release());
            all.erase (it);
            owned->setVisible (false);
            juce::MessageManager::callAsync ([owned] {});
        }

        void PresetWindow::closeButtonPressed() { closePresetLater (effectId); }
    }

    void EffectPresetView::open (Studio& studio, model::Id effectId, juce::Component& anchor)
    {
        auto& all = presetWindows();
        if (const auto it = all.find (effectId); it != all.end())
        {
            it->second->setVisible (true);
            it->second->toFront (true);
            return;
        }

        int ch = -1;
        const auto* e = studio.project().findEffect (effectId, &ch);
        if (e == nullptr)
            return;
        const auto type = dsp::effectTypeFromString (e->type).value_or (dsp::EffectType::studioEq);
        const auto& mixer = studio.project().mixer;
        const auto where = ch == 0 ? juce::String ("Master")
                                   : "Ch " + juce::String (ch) + (ch > 0 && ch < static_cast<int> (mixer.size())
                                                                      ? "  " + juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str()) : juce::String());

        auto view = std::make_unique<EffectPresetView> (studio, effectId);
        const auto area = activeMonitorArea (&anchor);
        const int w = std::min (width, std::max (minWidth, area.getWidth() - 48));
        const int h = std::min (height, std::max (minHeight, area.getHeight() - 80));
        view->setSize (w, h);

        auto window = std::make_unique<PresetWindow> (effectId, juce::String (dsp::displayName (type)) + " presets  ·  " + where, std::move (view));
        centreWindowOnActiveMonitor (*window, &anchor);
        window->setVisible (true);
        window->toFront (true);
        all[effectId] = std::move (window);
    }

    void EffectPresetView::close (model::Id effectId)
    {
        closePresetLater (effectId);
    }

    void EffectPresetView::closeAll()
    {
        presetWindows().clear();
    }

    bool EffectPresetView::hasBuiltInPresets (dsp::EffectType t) { return t == dsp::EffectType::studioEq || ! dsp::builtInPresets (t).empty(); }

    model::Effect* EffectPresetView::effect() { return studio.project().findEffect (effectId); }

    // ---------------------------------------------------------------------------------
    void EffectPresetView::reload()
    {
        cards.clear();
        if (fxType == dsp::EffectType::studioEq)
            for (const auto& p : eq::presets())
                cards.push_back ({ juce::String::fromUTF8 (p.name.c_str()), juce::String::fromUTF8 (p.group.c_str()),
                                   juce::String::fromUTF8 (p.description.c_str()), eq::valuesFor (p), true, false, {} });
        for (const auto& p : dsp::builtInPresets (fxType))
            cards.push_back ({ juce::String::fromUTF8 (p.name.c_str()), juce::String::fromUTF8 (p.group.c_str()),
                               juce::String::fromUTF8 (p.description.c_str()), dsp::valuesFor (fxType, p),
                               false, fxType == dsp::EffectType::mrAutoPitch, {} });
        for (const auto& u : effectPresets::listFor (studio.userLibraryFolder(), fxType))
            if (u.type == fxType)
                cards.push_back ({ u.name, "Yours", u.description, effectPresets::valuesFor (u), false, false, u.file });
        filter();
    }

    void EffectPresetView::filter()
    {
        shown.clear();
        const auto group = groups[static_cast<size_t> (std::clamp (selectedGroup(), 0, static_cast<int> (groups.size()) - 1))];
        const auto words = juce::StringArray::fromTokens (search.getText().trim(), true);
        for (size_t i = 0; i < cards.size(); ++i)
        {
            const auto& c = cards[i];
            if (group != "All" && c.group != group)
                continue;
            bool match = true;
            for (const auto& w : words)
                match = match && (c.name.containsIgnoreCase (w) || c.group.containsIgnoreCase (w) || c.description.containsIgnoreCase (w));
            if (match)
                shown.push_back (static_cast<int> (i));
        }
        if (shown.empty())
            status = group == "Yours" && words.isEmpty() ? "No presets of your own yet: set the effect up, then Save as preset."
                                                         : "No preset matches.";
        else
            status = juce::String (static_cast<int> (shown.size())) + (shown.size() == 1 ? " preset" : " presets")
                     + (hearOnHover.getToggleState() ? ". Rest on a card to hear it, click to use it." : ". Click a card to use it.");
        hovered = -1;
        repaint();
    }

    juce::String EffectPresetView::shownName (int i) const
    {
        return i >= 0 && i < static_cast<int> (shown.size()) ? cards[static_cast<size_t> (shown[static_cast<size_t> (i)])].name : juce::String();
    }

    int EffectPresetView::selectedGroup() const { return groupsInBox() ? groupBox.getSelectedItemIndex() : groupBar->getSelected(); }

    void EffectPresetView::setGroup (int index)
    {
        const auto i = std::clamp (index, 0, static_cast<int> (groups.size()) - 1);
        groupBar->setSelected (i);
        groupBox.setSelectedItemIndex (i, juce::dontSendNotification);
        firstRow = 0;
        filter();
    }

    void EffectPresetView::setSearch (const juce::String& t) { search.setText (t, juce::dontSendNotification); firstRow = 0; filter(); }

    std::vector<float> EffectPresetView::valuesToApply (const Card& c)
    {
        auto v = c.values;
        if (c.keepOutput && fxType == dsp::EffectType::studioEq && static_cast<size_t> (eq::outputIndex) < v.size())
        {
            float out = 0.0f;
            if (previewBase)
            {
                if (const auto it = previewBase->find ("output"); it != previewBase->end())
                    out = it->second;
            }
            else if (const auto* e = effect())
                out = valueOf (*e, dsp::paramSpecs (fxType)[static_cast<size_t> (eq::outputIndex)]);
            v[static_cast<size_t> (eq::outputIndex)] = out;
        }
        if (c.keepPitchKey && fxType == dsp::EffectType::mrAutoPitch)
        {
            const auto& specs = dsp::paramSpecs (fxType);
            const auto* e = effect();
            for (size_t i = 0; i < specs.size() && i < v.size(); ++i)
            {
                if (! dsp::mrAutoPitch::isKeyOrRefParamId (specs[i].id))
                    continue;
                if (previewBase)
                {
                    if (const auto it = previewBase->find (specs[i].id); it != previewBase->end())
                        v[i] = it->second;
                    else
                        v[i] = specs[i].defaultValue;
                }
                else if (e != nullptr)
                {
                    v[i] = valueOf (*e, specs[i]);
                }
            }
        }
        return v;
    }

    bool EffectPresetView::inUse (const Card& c)
    {
        const auto* e = effect();
        if (e == nullptr)
            return false;
        const auto& specs = dsp::paramSpecs (fxType);
        for (size_t i = 0; i < specs.size() && i < c.values.size(); ++i)
        {
            if (c.keepOutput && static_cast<int> (i) == eq::outputIndex)
                continue;
            if (c.keepPitchKey && fxType == dsp::EffectType::mrAutoPitch && dsp::mrAutoPitch::isKeyOrRefParamId (specs[i].id))
                continue;
            float now = specs[i].defaultValue;
            if (previewBase)
            {
                if (const auto it = previewBase->find (specs[i].id); it != previewBase->end())
                    now = it->second;
            }
            else
                now = valueOf (*e, specs[i]);
            if (std::abs (now - c.values[i]) > 0.001f * std::max (1.0f, std::abs (c.values[i])))
                return false;
        }
        return true;
    }

    void EffectPresetView::preview (int i)
    {
        auto* e = effect();
        if (e == nullptr)
        {
            previewBase.reset();
            previewing = -1;
            return;
        }
        if (i < 0 || i >= static_cast<int> (shown.size()))
        {
            if (previewBase)
            {
                e->params = *previewBase;
                previewBase.reset();
                previewing = -1;
                const juce::ScopedValueSetter<bool> own (applying, true);
                studio.changed();
            }
            return;
        }
        if (previewing == i)
            return;
        if (! previewBase)
            previewBase = e->params;
        const auto values = valuesToApply (cards[static_cast<size_t> (shown[static_cast<size_t> (i)])]);
        const auto& specs = dsp::paramSpecs (fxType);
        for (size_t k = 0; k < specs.size() && k < values.size(); ++k)
            e->params[specs[k].id] = values[k];
        previewing = i;
        const juce::ScopedValueSetter<bool> own (applying, true);
        studio.changed();
    }

    juce::String EffectPresetView::apply (int i)
    {
        if (i < 0 || i >= static_cast<int> (shown.size()) || effect() == nullptr)
            return {};
        const auto& card = cards[static_cast<size_t> (shown[static_cast<size_t> (i)])];
        const auto values = valuesToApply (card);
        auto before = studio.project();
        if (previewBase)
            if (auto* old = before.findEffect (effectId))
                old->params = *previewBase;
        previewBase.reset();
        previewing = -1;
        auto* e = effect();
        const auto& specs = dsp::paramSpecs (fxType);
        for (size_t k = 0; k < specs.size() && k < values.size(); ++k)
            e->params[specs[k].id] = values[k];
        {
            const juce::ScopedValueSetter<bool> own (applying, true);
            studio.checkpointFrom (std::move (before));
            studio.changed();
        }
        status = card.name + " is on the " + juce::String (dsp::displayName (fxType)) + ". Ctrl+Z undoes it.";
        studio.setMessage (status);
        repaint();
        return status;
    }

    juce::String EffectPresetView::saveCurrent (const juce::String& name)
    {
        preview (-1);
        const auto* e = effect();
        if (e == nullptr)
            return "The effect is gone.";
        effectPresets::UserPreset p;
        p.type = fxType;
        p.name = name.trim();
        for (const auto& s : dsp::paramSpecs (fxType))
            p.params[s.id] = valueOf (*e, s);
        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), fxType);
        const auto existed = effectPresets::fileFor (folder, p.name).existsAsFile();
        const auto saved = effectPresets::save (folder, p);
        reload();
        status = saved.failed() ? saved.getErrorMessage() : (existed ? "Replaced your preset " : "Saved your preset ") + p.name + ". It is under Yours.";
        repaint();
        return status;
    }

    void EffectPresetView::askToSave()
    {
        auto* w = new juce::AlertWindow ("Save as preset", "Keeps this " + juce::String (dsp::displayName (fxType)) + "'s settings for any song.",
                                         juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", "My preset");
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*w, this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<EffectPresetView> (this), w] (int result)
        {
            if (safe != nullptr && result == 1)
                safe->studio.setMessage (safe->saveCurrent (w->getTextEditorContents ("name")));
        }), true);
    }

    void EffectPresetView::showCardMenu (int i)
    {
        if (i < 0 || i >= static_cast<int> (shown.size()))
            return;
        const auto card = cards[static_cast<size_t> (shown[static_cast<size_t> (i)])];
        juce::PopupMenu m;
        m.addItem ("Use " + card.name, [this, i] { apply (i); });
        if (card.file.existsAsFile())
        {
            m.addSeparator();
            m.addItem ("Delete " + card.name + "...", [safe = juce::Component::SafePointer<EffectPresetView> (this), card]
            {
                juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Delete preset",
                    "Delete " + card.name + "? Songs that use it keep their settings; the file goes to the trash where the system has one.",
                    "Delete", "Cancel", nullptr, juce::ModalCallbackFunction::create ([safe, card] (int ok)
                    {
                        if (ok != 1 || safe == nullptr)
                            return;
                        const auto gone = card.file.moveToTrash() || card.file.deleteFile();
                        safe->reload();
                        safe->studio.setMessage (gone ? "Deleted your preset " + card.name : "Could not delete " + card.name);
                    }));
            });
            m.addItem ("Show the presets folder", [f = card.file] { f.revealToUser(); });
        }
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
    }

    void EffectPresetView::projectChanged()
    {
        if (applying)
            return;
        // Someone else changed the song (undo, another window): our saved settings are stale.
        previewBase.reset();
        previewing = -1;
        if (effect() == nullptr)
        {
            if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
                box->dismiss();
            else
                juce::MessageManager::callAsync ([id = effectId] { close (id); });
        }
        repaint();
    }

    // ---------------------------------------------------------------------------------
    int EffectPresetView::columnCount() const
    {
        return std::clamp ((gridArea().getWidth() + space::md) / (230 + space::md), 1, 5);
    }

    juce::Rectangle<int> EffectPresetView::gridArea() const
    {
        return getLocalBounds().reduced (space::lg).withTrimmedTop (headerHeight - space::lg).withTrimmedBottom (footerHeight);
    }

    juce::Rectangle<int> EffectPresetView::cardBounds (int i) const
    {
        const auto area = gridArea();
        const int cols = columnCount();
        const auto row = i / cols - firstRow;
        const auto col = i % cols;
        const auto w = (area.getWidth() - (cols - 1) * space::md) / cols;
        return { area.getX() + col * (w + space::md), area.getY() + row * (cardHeight + space::md), w, cardHeight };
    }

    int EffectPresetView::rowsShown() const
    {
        return std::max (1, (gridArea().getHeight() + space::md) / (cardHeight + space::md));
    }

    void EffectPresetView::scrollToShow (int i)
    {
        if (i < 0 || i >= static_cast<int> (shown.size()))
            return;
        const auto row = i / columnCount();
        if (row < firstRow)
            firstRow = row;
        else if (row >= firstRow + rowsShown())
            firstRow = row - rowsShown() + 1;
        repaint();
    }

    int EffectPresetView::cardAt (juce::Point<int> p) const
    {
        if (! gridArea().contains (p))
            return -1;
        const int cols = columnCount();
        for (int i = firstRow * cols; i < static_cast<int> (shown.size()); ++i)
        {
            const auto b = cardBounds (i);
            if (b.getBottom() > gridArea().getBottom())
                break;
            if (b.contains (p))
                return i;
        }
        return -1;
    }

    void EffectPresetView::resized()
    {
        auto r = getLocalBounds().reduced (space::lg);
        auto title = r.removeFromTop (28);
        hearOnHover.setBounds (title.removeFromRight (130).withSizeKeepingCentre (130, 24));
        r.removeFromTop (space::md);
        auto bar = r.removeFromTop (size::controlHeight);
        const int searchW = std::min (200, std::max (130, bar.getWidth() / 3));
        search.setBounds (bar.removeFromRight (searchW));
        bar.removeFromRight (space::md);
        groupBox.setBounds (bar.withWidth (std::min (bar.getWidth(), 200)));
        groupBar->setBounds (bar.removeFromLeft (std::min (bar.getWidth(), 90 * static_cast<int> (groups.size()))));
        auto footer = getLocalBounds().reduced (space::lg).removeFromBottom (size::controlHeight);
        saveButton.setBounds (footer.removeFromRight (150));

        const int cols = columnCount();
        const int rowsTotal = (static_cast<int> (shown.size()) + cols - 1) / cols;
        firstRow = std::clamp (firstRow, 0, std::max (0, rowsTotal - rowsShown()));
    }

    void EffectPresetView::paint (juce::Graphics& g)
    {
        if (findParentComponentOfClass<juce::CallOutBox>() == nullptr)
            g.fillAll (colour::panel);
        auto r = getLocalBounds().reduced (space::lg);
        auto title = r.removeFromTop (28);
        g.setColour (colour::text);
        g.setFont (font (type::display, Weight::semibold));
        g.drawText (juce::String (dsp::displayName (fxType)) + " presets", title, juce::Justification::centredLeft);

        const auto area = gridArea();
        const int cols = columnCount();
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (area);
            for (int i = firstRow * cols; i < static_cast<int> (shown.size()); ++i)
            {
                const auto b = cardBounds (i);
                if (b.getBottom() > area.getBottom())
                    break;
                const auto& c = cards[static_cast<size_t> (shown[static_cast<size_t> (i)])];
                paintCard (g, c, b, i == hovered, inUse (c));
            }
        }
        // Where the grid is scrolled to.
        const auto rowsTotal = (static_cast<int> (shown.size()) + cols - 1) / cols;
        if (rowsTotal > rowsShown())
        {
            const auto h = static_cast<float> (area.getHeight()) * static_cast<float> (rowsShown()) / static_cast<float> (rowsTotal);
            const auto top = static_cast<float> (area.getY()) + static_cast<float> (area.getHeight()) * static_cast<float> (firstRow) / static_cast<float> (rowsTotal);
            g.setColour (colour::lineStrong);
            g.fillRoundedRectangle (static_cast<float> (area.getRight() + 4), top, 3.0f, h, 1.5f);
        }

        auto footer = getLocalBounds().reduced (space::lg).removeFromBottom (size::controlHeight).withTrimmedRight (150 + space::md);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        g.drawFittedText (status, footer, juce::Justification::centredLeft, 2);
    }

    void EffectPresetView::paintCard (juce::Graphics& g, const Card& c, juce::Rectangle<int> b, bool hover, bool used)
    {
        const auto box = b.toFloat();
        g.setColour (hover ? colour::controlHover : colour::control);
        g.fillRoundedRectangle (box, size::radius);
        g.setColour (used ? colour::accent : hover ? colour::lineStrong : colour::hairline);
        g.drawRoundedRectangle (box.reduced (0.5f), size::radius, used ? 1.5f : 1.0f);

        auto inner = b.reduced (space::md, space::sm);
        auto top = inner.removeFromTop (20);
        if (used)
        {
            auto chip = top.removeFromRight (52).withSizeKeepingCentre (52, 16).toFloat();
            g.setColour (colour::accentSoft);
            g.fillRoundedRectangle (chip, 8.0f);
            g.setColour (colour::text);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText ("In use", chip, juce::Justification::centred);
        }
        g.setColour (colour::text);
        g.setFont (font (type::body, Weight::semibold));
        g.drawFittedText (c.name, top, juce::Justification::centredLeft, 1, 0.7f);   // long names end in the part that matters
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        g.drawText (c.group.toUpperCase(), inner.removeFromTop (14), juce::Justification::centredLeft);

        auto plot = inner.removeFromTop (42).toFloat().reduced (0.0f, 2.0f);
        g.setColour (colour::canvas.withAlpha (0.6f));
        g.fillRoundedRectangle (plot, size::radiusSmall);
        if (fxType == dsp::EffectType::studioEq)
        {
            auto values = c.values;
            if (static_cast<size_t> (eq::outputIndex) < values.size())
                values[static_cast<size_t> (eq::outputIndex)] = 0.0f;   // the shape, not the level
            const auto st = eq::Settings::fromValues (values);
            constexpr float rangeDb = 5.0f;
            const auto midY = plot.getCentreY();
            g.setColour (colour::hairline);
            g.drawHorizontalLine (juce::roundToInt (midY), plot.getX(), plot.getRight());
            juce::Path curve, fill;
            constexpr int points = 64;
            for (int k = 0; k <= points; ++k)
            {
                const auto t = static_cast<float> (k) / points;
                const auto hz = 20.0 * std::pow (1000.0, static_cast<double> (t));
                const auto db = std::clamp (eq::responseDb (st, hz), -rangeDb, rangeDb);
                const auto x = plot.getX() + t * plot.getWidth();
                const auto y = midY - db / rangeDb * (plot.getHeight() * 0.5f - 2.0f);
                if (k == 0) { curve.startNewSubPath (x, y); fill.startNewSubPath (x, midY); }
                else curve.lineTo (x, y);
                fill.lineTo (x, y);
            }
            fill.lineTo (plot.getRight(), midY);
            fill.closeSubPath();
            g.setColour (colour::accentSoft);
            g.fillPath (fill);
            g.setColour (colour::accent);
            g.strokePath (curve, juce::PathStrokeType (1.5f));
            if (st.dynamicOn())
            {
                const auto t = static_cast<float> (std::log (st.dynFreq / 20.0f) / std::log (1000.0f));
                const auto x = plot.getX() + t * plot.getWidth();
                juce::Path d;
                d.addTriangle (x, midY - 5.0f, x - 4.0f, midY + 3.0f, x + 4.0f, midY + 3.0f);
                g.setColour (colour::warning);
                g.fillPath (d);
            }
        }
        else if (fxType == dsp::EffectType::mrToneEq && c.values.size() >= 6)
        {
            constexpr float rangeDb = 6.0f;
            const auto midY = plot.getCentreY();
            g.setColour (colour::hairline);
            g.drawHorizontalLine (juce::roundToInt (midY), plot.getX(), plot.getRight());
            juce::Path curve, fill;
            constexpr int points = 64;
            const double lowGain = c.values[dsp::mrToneEq::lowGainIndex];
            const double lowFreq = c.values[dsp::mrToneEq::lowFreqIndex];
            const double highFreq = c.values[dsp::mrToneEq::highFreqIndex];
            const double highGain = c.values[dsp::mrToneEq::highGainIndex];
            const float inDrive = c.values[dsp::mrToneEq::inputIndex];
            for (int k = 0; k <= points; ++k)
            {
                const auto t = static_cast<float> (k) / points;
                const auto hz = 20.0 * std::pow (1000.0, static_cast<double> (t));
                const auto db = std::clamp (static_cast<float> (dsp::mrToneEq::shelfMagnitudeDb (hz, lowFreq, lowGain, highFreq, highGain)), -rangeDb, rangeDb);
                const auto x = plot.getX() + t * plot.getWidth();
                const auto y = midY - db / rangeDb * (plot.getHeight() * 0.5f - 2.0f);
                if (k == 0) { curve.startNewSubPath (x, y); fill.startNewSubPath (x, midY); }
                else curve.lineTo (x, y);
                fill.lineTo (x, y);
            }
            fill.lineTo (plot.getRight(), midY);
            fill.closeSubPath();
            g.setColour (colour::accentSoft);
            g.fillPath (fill);
            g.setColour (colour::accent);
            g.strokePath (curve, juce::PathStrokeType (1.5f));
            if (std::abs (inDrive) > 0.05f)
            {
                g.setColour (colour::textDim);
                g.setFont (monoFont (9.5f));
                g.drawText ("IN " + juce::String (inDrive > 0.0f ? "+" : "") + juce::String (inDrive, 1) + " dB",
                            plot.reduced (5.0f, 2.0f).toNearestInt(), juce::Justification::bottomRight, false);
            }
        }
        else
        {
            // No curve for this effect: name the settings that differ from the defaults.
            const auto& specs = dsp::paramSpecs (fxType);
            juce::StringArray changed;
            for (size_t k = 0; k < specs.size() && k < c.values.size(); ++k)
                if (std::abs (c.values[k] - specs[k].defaultValue) > 0.001f)
                    changed.add (specs[k].name);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawFittedText (changed.isEmpty() ? juce::String ("The default settings") : "Changes " + changed.joinIntoString (", "),
                              plot.reduced (6.0f, 2.0f).toNearestInt(), juce::Justification::centredLeft, 2);
        }

        inner.removeFromTop (space::xs);
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        g.drawFittedText (c.description.isNotEmpty() ? c.description : juce::String ("Your own preset."), inner, juce::Justification::topLeft, 2);
    }

    // ---------------------------------------------------------------------------------
    void EffectPresetView::mouseMove (const juce::MouseEvent& e)
    {
        const auto i = cardAt (e.getPosition());
        if (i != hovered)
        {
            hovered = i;
            repaint();
        }
        if (hearOnHover.getToggleState())
            preview (i);
    }

    void EffectPresetView::mouseExit (const juce::MouseEvent&)
    {
        hovered = -1;
        preview (-1);
        repaint();
    }

    void EffectPresetView::mouseDown (const juce::MouseEvent& e)
    {
        const auto i = cardAt (e.getPosition());
        if (i < 0)
            return;
        if (e.mods.isPopupMenu())
            showCardMenu (i);
        else
            apply (i);
    }

    void EffectPresetView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        if (! gridArea().contains (e.getPosition()))
            return;
        const int cols = columnCount();
        const auto rowsTotal = (static_cast<int> (shown.size()) + cols - 1) / cols;
        firstRow = std::clamp (firstRow + (w.deltaY < 0 ? 1 : -1), 0, std::max (0, rowsTotal - rowsShown()));
        hovered = cardAt (e.getPosition());
        if (hearOnHover.getToggleState())
            preview (hovered);
        repaint();
    }
}
