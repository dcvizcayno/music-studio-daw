#include "PluginPicker.h"
#include "InstrumentBrand.h"

#include "BrowserPanel.h"
#include "../ItemTips.h"

#include <ms/dsp/Effects.h>
#include <ms/model/GeneralMidi.h>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int tileWidth = 176;
        constexpr int tileHeight = 56;
        constexpr int gap = space::sm;
        constexpr int sectionGap = 36;
        constexpr int headerHeight = 52;
    }

    // =================================================================================
    class PluginPicker::Grid final : public juce::Component, public juce::TooltipClient
    {
    public:
        explicit Grid (PluginPicker& o) : owner (o) {}

        /** Lays the tiles out for the width; returns the height needed. */
        int layout (int width)
        {
            boxes.clear();
            headers.clear();
            columns = std::max (1, (width - space::lg * 2 + gap) / (tileWidth + gap));
            const auto w = (width - space::lg * 2 - gap * (columns - 1)) / columns;
            int y = space::sm;
            for (size_t s = 0; s < owner.sections.size(); ++s)
            {
                const auto& section = owner.sections[s];
                headers.push_back ({ space::lg, y, width - space::lg * 2, sectionGap - space::sm });
                y += sectionGap;
                for (size_t t = 0; t < section.tiles.size(); ++t)
                {
                    const auto col = static_cast<int> (t) % columns;
                    const auto row = static_cast<int> (t) / columns;
                    boxes.push_back ({ s, t, { space::lg + col * (w + gap), y + row * (tileHeight + gap), w, tileHeight } });
                }
                const auto rows = (static_cast<int> (section.tiles.size()) + columns - 1) / columns;
                y += rows * (tileHeight + gap) + space::sm;
            }
            highlight = boxes.empty() ? -1 : juce::jlimit (0, static_cast<int> (boxes.size()) - 1, highlight);
            return y + space::lg;
        }

        void resetHighlight() { highlight = boxes.empty() ? -1 : 0; repaint(); }

        const Tile* highlighted() const
        {
            return highlight >= 0 && highlight < static_cast<int> (boxes.size()) ? &tileOf (boxes[static_cast<size_t> (highlight)]) : nullptr;
        }

        /** Arrow keys: dx moves along a row, dy by rows (in the flat tile order). */
        void moveHighlight (int dx, int dy)
        {
            if (boxes.empty())
                return;
            if (dy != 0)
            {
                // Up and down go to the nearest tile above or below, across sections.
                const auto from = boxes[static_cast<size_t> (std::max (0, highlight))].bounds;
                int best = -1, bestScore = std::numeric_limits<int>::max();
                for (size_t i = 0; i < boxes.size(); ++i)
                {
                    const auto& b = boxes[i].bounds;
                    if ((dy > 0 && b.getY() <= from.getY()) || (dy < 0 && b.getY() >= from.getY()))
                        continue;
                    const auto score = std::abs (b.getY() - from.getY()) * 4 + std::abs (b.getX() - from.getX());
                    if (score < bestScore)
                    {
                        bestScore = score;
                        best = static_cast<int> (i);
                    }
                }
                if (best >= 0)
                    highlight = best;
            }
            else
                highlight = juce::jlimit (0, static_cast<int> (boxes.size()) - 1, highlight + dx);
            if (auto* vp = findParentComponentOfClass<juce::Viewport>())
                scrollTo (*vp);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto& lib = owner.studio.browserLibrary();
            for (size_t s = 0; s < headers.size() && s < owner.sections.size(); ++s)
            {
                const auto& section = owner.sections[s];
                auto h = headers[s];
                g.setColour (colour::textDim);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawText (section.name.toUpperCase(), h, juce::Justification::bottomLeft);
                g.setColour (colour::textFaint);
                g.setFont (monoFont (type::caption - 1.0f));
                g.drawText (section.tiles.empty() ? juce::String ("none") : juce::String (static_cast<int> (section.tiles.size())), h,
                            juce::Justification::bottomRight);
                if (section.tiles.empty())
                {
                    g.setFont (font (type::caption));
                    g.drawText (section.name == "Starred" ? juce::String ("Right-click a tile to star it; starred tiles come first.")
                                                          : owner.emptyHint,
                                h.translated (0, sectionGap - space::sm), juce::Justification::topLeft);
                }
            }

            for (size_t i = 0; i < boxes.size(); ++i)
            {
                const auto& box = boxes[i];
                const auto& tile = tileOf (box);
                const auto r = box.bounds.toFloat();
                const bool lit = static_cast<int> (i) == highlight;
                const bool hovered = static_cast<int> (i) == hover;
                g.setColour (lit ? colour::accentSoft : hovered ? colour::controlHover : colour::control);
                g.fillRoundedRectangle (r, size::radius);
                g.setColour (lit ? colour::accent : colour::line);
                g.drawRoundedRectangle (r.reduced (0.5f), size::radius, 1.0f);

                auto content = box.bounds.reduced (space::md, space::sm);
                drawIcon (g, tile.icon, content.removeFromLeft (20).withSizeKeepingCentre (20, 20).toFloat(), tile.colour);
                content.removeFromLeft (space::sm);
                if (tile.key.isNotEmpty() && lib.isStarred (tile.key))
                    drawIcon (g, icons::star(), content.removeFromRight (14).withSizeKeepingCentre (12, 12).toFloat(), colour::accent);
                g.setColour (colour::text);
                g.setFont (font (type::label, Weight::medium));
                g.drawText (tile.label, content.removeFromTop (content.getHeight() / 2), juce::Justification::bottomLeft, true);
                g.setColour (colour::textFaint);
                g.setFont (font (type::caption));
                g.drawText (tile.detail, content, juce::Justification::topLeft, true);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto i = indexAt (e.getPosition());
            if (i != hover)
            {
                hover = i;
                repaint();
            }
            setMouseCursor (i >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        }

        /** The tile under the mouse, with the browser's text (ADR-0227). */
        juce::String getTooltip() override
        {
            if (hover < 0 || hover >= static_cast<int> (boxes.size()))
                return {};
            const auto& tile = tileOf (boxes[static_cast<size_t> (hover)]);
            if (! tile.effect)
                return itemtips::tooltipText (itemtips::forSound (tile.spec));
            const auto type = tile.spec.startsWith ("builtin:") ? dsp::effectTypeFromString (tile.spec.substring (8).toStdString()) : std::nullopt;
            return type ? itemtips::tooltipText (itemtips::forEffect (*type)) : juce::String();
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hover = -1;
            repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const auto i = indexAt (e.getPosition());
            if (i < 0)
                return;
            const auto tile = tileOf (boxes[static_cast<size_t> (i)]);
            if (e.mods.isPopupMenu())
            {
                if (tile.key.isEmpty())
                    return;
                auto& lib = owner.studio.browserLibrary();
                juce::PopupMenu menu;
                menu.addItem (lib.isStarred (tile.key) ? "Remove star" : "Star", [safe = juce::Component::SafePointer<PluginPicker> (&owner), key = tile.key]
                              {
                                  if (safe == nullptr) return;
                                  safe->studio.browserLibrary().toggleStarred (key);
                                  safe->studio.saveBrowserLibrary();
                              });
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
                return;
            }
            owner.pick (tile);
        }

    private:
        struct Box
        {
            size_t section, tile;
            juce::Rectangle<int> bounds;
        };

        const Tile& tileOf (const Box& b) const { return owner.sections[b.section].tiles[b.tile]; }

        int indexAt (juce::Point<int> p) const
        {
            for (size_t i = 0; i < boxes.size(); ++i)
                if (boxes[i].bounds.contains (p))
                    return static_cast<int> (i);
            return -1;
        }

        void scrollTo (juce::Viewport& vp)
        {
            if (highlight < 0)
                return;
            const auto b = boxes[static_cast<size_t> (highlight)].bounds;
            auto view = vp.getViewPosition();
            if (b.getY() - sectionGap < view.y)
                view.y = std::max (0, b.getY() - sectionGap);
            else if (b.getBottom() > view.y + vp.getMaximumVisibleHeight())
                view.y = b.getBottom() + space::sm - vp.getMaximumVisibleHeight();
            vp.setViewPosition (view);
        }

        PluginPicker& owner;
        std::vector<Box> boxes;
        std::vector<juce::Rectangle<int>> headers;
        int columns = 1, hover = -1, highlight = 0;
    };

    // =================================================================================
    bool PluginPicker::Arrows::keyPressed (const juce::KeyPress& key, juce::Component*)
    {
        // Up and Down move between tiles while typing; Left and Right stay with the text.
        if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
        {
            owner.grid->moveHighlight (0, key == juce::KeyPress::upKey ? -1 : 1);
            return true;
        }
        return false;
    }

    PluginPicker::PluginPicker (Studio& s) : studio (s)
    {
        setWantsKeyboardFocus (true);
        grid = std::make_unique<Grid> (*this);
        viewport.setViewedComponent (grid.get(), false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);

        search.setTextToShowWhenEmpty ("Type to filter: synth, *verb, kick OR snare", colour::textFaint);
        search.setFont (font (type::body));
        search.setIndents (28, 7);
        search.onTextChange = [this] { rebuild(); grid->resetHighlight(); };
        search.onReturnKey = [this]
        {
            if (const auto* t = grid->highlighted())
                pick (*t);
        };
        search.onEscapeKey = [this] { close(); };
        search.addKeyListener (&arrows);
        addAndMakeVisible (search);
        studio.addListener (this);
    }

    PluginPicker::~PluginPicker()
    {
        search.removeKeyListener (&arrows);
        studio.removeListener (this);
    }

    void PluginPicker::open()
    {
        if (auto* parent = getParentComponent())
            setBounds (parent->getLocalBounds());
        search.clear();
        rebuild();
        grid->resetHighlight();
        viewport.setViewPosition (0, 0);
        setVisible (true);
        toFront (false);
        search.grabKeyboardFocus();
    }

    void PluginPicker::close()
    {
        setVisible (false);
        if (auto* parent = getParentComponent())
            parent->grabKeyboardFocus();
    }

    void PluginPicker::rebuild()
    {
        const auto query = browser::Query::parse (search.getText().trim());
        const auto& lib = studio.browserLibrary();
        Section starred { "Starred", {} }, instruments { "Instruments", {} }, effects { "Effects", {} };
        auto add = [&] (Section& section, Tile t)
        {
            juce::StringArray fields { t.label, t.detail };
            if (t.key.startsWith ("builtin:") && ! t.key.startsWith ("builtin:fx:"))
                instrumentBrand::addSearchTerms (fields, t.detail);
            fields.addArray (lib.tags (t.key));
            if (! query.matches (fields))
                return;
            if (lib.isStarred (t.key))
                starred.tiles.push_back (t);
            section.tiles.push_back (std::move (t));
        };

        for (const auto& b : builtinSounds())
        {
            Tile t;
            t.label = b.label;
            t.spec = b.spec;
            t.key = "builtin:" + b.spec;
            t.detail = instrumentBrand::forSound (b.spec, b.drum);
            if (b.drum && b.spec.startsWith ("gm:"))
                t.detail += " kit";
            t.icon = b.drum ? icons::drum() : icons::keys();
            t.colour = juce::Colour (model::paletteColour (b.drum ? 3 : (b.spec.startsWith ("gm:") ? 5 : 0)));
            add (instruments, t);
        }
        // Starred General MIDI sounds that are not among the favourites still show.
        for (const auto& key : lib.starredKeys())
            if (key.startsWith ("builtin:gm:"))
            {
                const auto spec = key.substring (8);
                const bool listed = std::any_of (builtinSounds().begin(), builtinSounds().end(), [&] (const BuiltinSound& b) { return b.spec == spec; });
                if (listed)
                    continue;
                Tile t;
                t.label = builtinLabel (spec);
                t.spec = spec;
                t.key = key;
                t.detail = instrumentBrand::bank;
                t.icon = icons::keys();
                t.colour = juce::Colour (model::paletteColour (5));
                juce::StringArray fields { t.label, t.detail };
                instrumentBrand::addSearchTerms (fields, t.detail);
                if (t.label.isNotEmpty() && query.matches (fields))
                    starred.tiles.push_back (t);
            }

        for (const auto type : dsp::allEffectTypes)
        {
            Tile t;
            t.label = dsp::displayName (type);
            t.spec = "builtin:" + juce::String (dsp::toString (type));
            t.key = "builtin:fx:" + juce::String (dsp::toString (type));
            t.effect = true;
            t.detail = juce::String::fromUTF8 ("Built-in \xc2\xb7 ") + dsp::describe (type);
            t.icon = icons::eqCurve();
            t.colour = colour::textDim;
            add (effects, std::move (t));
        }

        for (const auto* e : studio.pluginCatalog().search ({}, std::nullopt, false))
        {
            if (! studio.isPluginVisibleInPickers (*e))
                continue;
            Tile t;
            t.label = e->name;
            t.key = "plugin:" + e->path;
            t.effect = ! e->isInstrument;
            t.spec = e->isInstrument ? "plugin:" + e->path : e->path;
            t.detail = e->format + (e->vendor.isNotEmpty() ? ", " + e->vendor : juce::String());
            t.icon = icons::plug();
            t.colour = e->isInstrument ? juce::Colour (model::paletteColour (0)) : colour::textDim;
            add (e->isInstrument ? instruments : effects, t);
        }

        sections.clear();
        sections.push_back (std::move (starred));
        sections.push_back (std::move (instruments));
        sections.push_back (std::move (effects));
        emptyHint = query.isEmpty() ? "No plugin effects scanned yet. Rescan plugins in the browser's Plugins tab." : "Nothing matches.";
        resized();
        repaint();
    }

    void PluginPicker::pick (const Tile& t)
    {
        close();
        if (t.effect)
        {
            if (onAddEffect)
                onAddEffect (t.spec);
        }
        else if (onAddInstrument)
            onAddInstrument (t.spec);
    }

    juce::Rectangle<int> PluginPicker::cardBounds() const
    {
        const auto w = std::min (900, getWidth() - space::xxl * 2);
        const auto h = std::min (600, getHeight() - space::xxl * 2);
        return getLocalBounds().withSizeKeepingCentre (std::max (300, w), std::max (240, h));
    }

    void PluginPicker::paint (juce::Graphics& g)
    {
        g.setColour (colour::canvas.withAlpha (0.72f));
        g.fillAll();
        const auto card = cardBounds().toFloat();
        g.setColour (colour::raised);
        g.fillRoundedRectangle (card, size::radius);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (card.reduced (0.5f), size::radius, 1.0f);

        auto header = cardBounds().removeFromTop (headerHeight).reduced (space::lg, 0);
        if (currentLook().editorialHeadings)
        {
            g.setColour (colour::text);
            g.setFont (displayFont (type::display));
            g.drawText ("Plugin picker", header, juce::Justification::centredLeft);
        }
        else
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText ("PLUGIN PICKER", header, juce::Justification::centredLeft);
        }
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        g.drawText ("Enter adds, arrows move, right-click stars, Esc closes", header.withTrimmedRight (330),
                    juce::Justification::centredRight);
        g.setColour (colour::hairline);
        g.fillRect (cardBounds().reduced (1, 0).withY (cardBounds().getY() + headerHeight).withHeight (1));

    }

    void PluginPicker::paintOverChildren (juce::Graphics& g)
    {
        drawIcon (g, icons::search(), search.getBounds().removeFromLeft (28).toFloat().withSizeKeepingCentre (15.0f, 15.0f), colour::textFaint);
    }

    void PluginPicker::resized()
    {
        auto card = cardBounds();
        auto header = card.removeFromTop (headerHeight);
        search.setBounds (header.removeFromRight (320).reduced (space::md, space::sm + 2));
        viewport.setBounds (card.reduced (1, space::xs));
        grid->setSize (viewport.getMaximumVisibleWidth(), 10);
        grid->setSize (viewport.getMaximumVisibleWidth(), grid->layout (viewport.getMaximumVisibleWidth()));
    }

    void PluginPicker::mouseDown (const juce::MouseEvent& e)
    {
        if (! cardBounds().contains (e.getPosition()))
            close();
    }

    bool PluginPicker::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::escapeKey)
        {
            close();
            return true;
        }
        if (key == juce::KeyPress::leftKey || key == juce::KeyPress::rightKey)
        {
            grid->moveHighlight (key == juce::KeyPress::leftKey ? -1 : 1, 0);
            return true;
        }
        if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
        {
            grid->moveHighlight (0, key == juce::KeyPress::upKey ? -1 : 1);
            return true;
        }
        if (key == juce::KeyPress::returnKey)
        {
            if (const auto* t = grid->highlighted())
                pick (*t);
            return true;
        }
        return true;   // the picker is modal while open: keys do not reach the window behind it
    }
}
