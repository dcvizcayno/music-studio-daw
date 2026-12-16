#include "LooksView.h"

#include "../ui/InstrumentIcons.h"

#include <ms/model/InstrumentIcons.h>

namespace ms::app
{
    using namespace ui;
    namespace pal = model::palette;

    namespace
    {
        juce::Colour tokenOf (const Look& look, const char* name)
        {
            const auto it = look.colours.find (name);
            if (it != look.colours.end())
                return it->second;
            return looks().front().colours.at (name);
        }

        juce::String codesOf (const pal::Result& r)
        {
            juce::StringArray codes;
            for (const char* t : { "canvas", "panel", "control", "text", "accent" })
                codes.add (pal::toHex (r.colours.at (t)));
            return codes.joinIntoString (" ");
        }
    }

    LooksView::LooksView()
    {
        nameField.setTextToShowWhenEmpty ("Name, e.g. Late Studio", colour::textFaint);
        nameField.setTooltip ("What the look is called in the Look menu");
        coloursField.setTextToShowWhenEmpty ("Canvas and signal, e.g. #16101a #ff8fb1  (or five codes: canvas, panel, control, text, signal)", colour::textFaint);
        coloursField.setTooltip ("Two hex codes (canvas, signal colour) or five (canvas, panel, control, text, signal). Paste a palette as it is.");
        for (auto* f : { &nameField, &coloursField })
        {
            f->setFont (font (type::body));
            f->setIndents (8, 6);
            f->onTextChange = [this] { updateDraft(); };
            addAndMakeVisible (*f);
        }
        saveButton.setTooltip ("Adds the look to the Look menu as your own and uses it");
        saveButton.onClick = [this] {
            if (draft && onSaveLook)
                onSaveLook (nameField.getText(), draftCodes());
            repaint();
        };
        removeButton.setTooltip ("Takes your look out of the Look menu");
        removeButton.onClick = [this] {
            if (onRemoveLook)
                onRemoveLook();
            removeButton.setVisible (builtInLookCount() < looks().size());
            repaint();
        };
        addAndMakeVisible (saveButton);
        addChildComponent (removeButton);
        removeButton.setVisible (builtInLookCount() < looks().size());

        // Start the draft from the user's look when there is one, so it can be tweaked.
        if (builtInLookCount() < looks().size())
        {
            const auto& mine = looks().back();
            juce::StringArray codes;
            for (const char* t : { "canvas", "panel", "control", "text", "accent" })
                codes.add (pal::toHex (tokenOf (mine, t).getARGB()));
            setDraft (mine.name, codes.joinIntoString (" "));
        }
        updateDraft();
        setSize (width, height);
    }

    void LooksView::open (juce::Component& anchor, std::function<void (LooksView&)> wire)
    {
        auto view = std::make_unique<LooksView>();
        if (wire)
            wire (*view);
        auto* top = anchor.getTopLevelComponent();
        juce::CallOutBox::launchAsynchronously (std::move (view), top->getLocalArea (&anchor, anchor.getLocalBounds()), top);
    }

    void LooksView::setDraft (const juce::String& name, const juce::String& codes)
    {
        nameField.setText (name, false);
        coloursField.setText (codes, false);
        updateDraft();
    }

    juce::String LooksView::draftCodes() const
    {
        return draft ? codesOf (*draft) : juce::String();
    }

    void LooksView::updateDraft()
    {
        draft.reset();
        if (const auto input = pal::parsePalette (coloursField.getText().toStdString()))
            draft = pal::derive (*input);
        saveButton.setEnabled (draft.has_value() && draft->passes());
        repaint();
    }

    void LooksView::lookAndFeelChanged()
    {
        for (auto* f : { &nameField, &coloursField })
        {
            f->applyColourToAllText (colour::text);
            f->setTextToShowWhenEmpty (f == &nameField ? "Name, e.g. Late Studio"
                                                       : "Canvas and signal, e.g. #16101a #ff8fb1  (or five codes: canvas, panel, control, text, signal)",
                                       colour::textFaint);
        }
        repaint();
    }

    juce::Rectangle<int> LooksView::cardArea (size_t index) const
    {
        const auto gap = space::sm;
        const auto w = (cardsArea.getWidth() - gap * (columns - 1)) / columns;
        const auto col = static_cast<int> (index) % columns, row = static_cast<int> (index) / columns;
        return { cardsArea.getX() + col * (w + gap), cardsArea.getY() + row * (cardHeight + gap), w, cardHeight };
    }

    juce::Rectangle<int> LooksView::iconCell (size_t index) const
    {
        const auto gap = space::xs + 2;
        const auto w = (iconsArea.getWidth() - gap * (iconColumns - 1)) / iconColumns;
        const auto col = static_cast<int> (index) % iconColumns, row = static_cast<int> (index) / iconColumns;
        return { iconsArea.getX() + col * (w + gap), iconsArea.getY() + row * (iconSize + gap), w, iconSize };
    }

    void LooksView::resized()
    {
        auto r = getLocalBounds().reduced (space::lg);
        r.removeFromTop (24 + space::sm);
        cardsArea = r.removeFromTop (cardHeight * rows + space::sm * (rows - 1));
        r.removeFromTop (space::lg);
        makeArea = r.removeFromTop (150);
        {
            auto m = makeArea.reduced (space::md);
            m.removeFromTop (20 + space::sm);
            auto fields = m.removeFromTop (size::controlHeight);
            auto buttons = fields.removeFromRight (240);
            saveButton.setBounds (buttons.removeFromRight (100));
            buttons.removeFromRight (space::sm);
            removeButton.setBounds (buttons.removeFromRight (132));
            fields.removeFromRight (space::sm);
            nameField.setBounds (fields.removeFromLeft (200));
            fields.removeFromLeft (space::sm);
            coloursField.setBounds (fields);
            m.removeFromTop (space::md);
            previewArea = m;
        }
        r.removeFromTop (space::lg);
        r.removeFromTop (20 + space::sm);
        iconsArea = r;
    }

    void LooksView::paintCard (juce::Graphics& g, const Look& look, juce::Rectangle<int> area) const
    {
        const auto card = area.toFloat();
        const bool current = look.id == currentLook().id;
        g.setColour (colour::raised);
        g.fillRoundedRectangle (card, size::radius);

        // A small picture of the look, drawn in its own colours.
        auto picture = card.reduced (1.0f).withHeight (card.getHeight() - 28.0f);
        {
            juce::Graphics::ScopedSaveState s (g);
            juce::Path clip;
            clip.addRoundedRectangle (picture.getX(), picture.getY(), picture.getWidth(), picture.getHeight(), size::radius, size::radius, true, true, false, false);
            g.reduceClipRegion (clip);
            g.setColour (tokenOf (look, "canvas"));
            g.fillRect (picture);
            auto inner = picture.reduced (8.0f, 7.0f);
            g.setColour (tokenOf (look, "panel"));
            g.fillRoundedRectangle (inner.removeFromTop (6.0f).withWidth (inner.getWidth() * 0.7f), 2.0f);
            inner.removeFromTop (5.0f);
            auto blocks = inner.removeFromTop (18.0f);
            const auto third = (blocks.getWidth() - 8.0f) / 3.0f;
            g.fillRoundedRectangle (blocks.removeFromLeft (third), 3.0f);
            blocks.removeFromLeft (4.0f);
            g.setColour (tokenOf (look, "accent"));
            g.fillRoundedRectangle (blocks.removeFromLeft (third), 3.0f);
            blocks.removeFromLeft (4.0f);
            g.setColour (tokenOf (look, "panel"));
            g.fillRoundedRectangle (blocks, 3.0f);
            inner.removeFromTop (6.0f);
            g.setColour (tokenOf (look, "text"));
            g.fillRoundedRectangle (inner.removeFromTop (5.0f).withWidth (inner.getWidth() * 0.4f), 2.0f);
            inner.removeFromTop (4.0f);
            g.setColour (tokenOf (look, "textDim"));
            g.fillRoundedRectangle (inner.removeFromTop (5.0f).withWidth (inner.getWidth() * 0.6f), 2.0f);
        }

        auto footer = area.withTrimmedTop (area.getHeight() - 28).reduced (space::sm, 0);
        g.setColour (colour::hairline);
        g.fillRect (area.getX(), footer.getY(), area.getWidth(), 1);
        g.setColour (tokenOf (look, "accent"));
        g.fillEllipse (footer.removeFromLeft (9).toFloat().withSizeKeepingCentre (9.0f, 9.0f));
        footer.removeFromLeft (space::sm - 2);
        const juce::String tag = current ? "in use" : look.id == customLookId ? "yours" : juce::String();
        if (tag.isNotEmpty())
        {
            g.setColour (current ? colour::accent : colour::textFaint);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText (tag, footer.removeFromRight (44), juce::Justification::centredRight);
        }
        g.setColour (colour::text);
        g.setFont (font (type::label, Weight::medium));
        g.drawText (look.name, footer, juce::Justification::centredLeft, true);

        g.setColour (current ? colour::accent : colour::line);
        g.drawRoundedRectangle (card.reduced (current ? 1.0f : 0.5f), size::radius, current ? 2.0f : 1.0f);
    }

    void LooksView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        auto r = getLocalBounds().reduced (space::lg);
        auto heading = r.removeFromTop (24);
        const auto sectionTitle = [&g] (juce::Rectangle<int>& row, const juce::String& title, const juce::String& hint) {
            g.setColour (colour::text);
            g.setFont (font (type::caption, Weight::semibold));
            const auto f = font (type::caption, Weight::semibold);
            const auto w = juce::GlyphArrangement::getStringWidthInt (f, title.toUpperCase()) + space::md;
            g.drawText (title.toUpperCase(), row.removeFromLeft (w), juce::Justification::centredLeft);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawText (hint, row, juce::Justification::centredLeft, true);
        };
        sectionTitle (heading, "Looks", "Click one to use it. Every look passes the WCAG 2.2 AA contrast checks.");

        for (size_t i = 0; i < looks().size() && i < static_cast<size_t> (columns * rows); ++i)
            paintCard (g, looks()[i], cardArea (i));

        // Make your own
        drawCard (g, makeArea.toFloat(), colour::line, size::radius);
        {
            auto title = makeArea.reduced (space::md).removeFromTop (20);
            sectionTitle (title, "Make your own", "A canvas and one signal colour, or five hex codes. The rest is worked out and checked for contrast.");
        }
        auto preview = previewArea;
        if (! draft)
        {
            g.setColour (colour::textFaint);
            g.setFont (font (type::label));
            g.drawText (coloursField.isEmpty() ? juce::String ("Type or paste the colours to see the look and its checks.")
                                               : juce::String ("Those colours do not read as two or five hex codes, such as #16101a #ff8fb1."),
                        preview.removeFromTop (20), juce::Justification::centredLeft);
        }
        else
        {
            const auto& c = draft->colours;
            auto swatches = preview.removeFromLeft (300);
            const char* names[] { "canvas", "panel", "control", "text", "accent" };
            const char* labels[] { "Canvas", "Panel", "Control", "Text", "Signal" };
            const auto w = (swatches.getWidth() - 4 * space::xs) / 5;
            for (int i = 0; i < 5; ++i)
            {
                auto cell = swatches.removeFromLeft (w);
                swatches.removeFromLeft (space::xs);
                auto chip = cell.removeFromTop (34).toFloat();
                g.setColour (juce::Colour (c.at (names[i])));
                g.fillRoundedRectangle (chip, size::radiusSmall);
                g.setColour (colour::line);
                g.drawRoundedRectangle (chip.reduced (0.5f), size::radiusSmall, 1.0f);
                g.setColour (colour::textDim);
                g.setFont (font (type::caption));
                g.drawText (labels[i], cell.removeFromTop (16), juce::Justification::centredLeft);
                g.setColour (colour::textFaint);
                g.setFont (monoFont (type::caption));
                g.drawText (juce::String (pal::toHex (c.at (names[i]))), cell.removeFromTop (14), juce::Justification::centredLeft);
            }
            preview.removeFromLeft (space::lg);

            int failing = 0;
            double worstText = 99.0;
            for (const auto& check : draft->checks)
            {
                failing += check.passes() ? 0 : 1;
                if (check.fg == "text")
                    worstText = std::min (worstText, check.ratio);
            }
            const auto onAccent = juce::Colour (c.at ("onAccent"));
            const auto accent = juce::Colour (c.at ("accent"));
            auto line = preview.removeFromTop (20);
            const auto ok = failing == 0;
            g.setColour (ok ? colour::success : colour::danger);
            g.fillEllipse (line.removeFromLeft (10).toFloat().withSizeKeepingCentre (8.0f, 8.0f));
            line.removeFromLeft (space::xs + 2);
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (ok ? juce::String ("Passes all ") + juce::String (static_cast<int> (draft->checks.size())) + " contrast checks (WCAG 2.2 AA)"
                           : juce::String (failing) + " contrast checks still fail",
                        line, juce::Justification::centredLeft, true);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawText (juce::String (draft->dark ? "Dark look." : "Light look.") + "  Text on canvas " + juce::String (worstText, 1)
                            + ":1 at its lowest, signal on panel " + juce::String (pal::contrast (accent.getARGB(), c.at ("panel")), 1) + ":1.",
                        preview.removeFromTop (18), juce::Justification::centredLeft, true);
            juce::StringArray notes;
            for (const auto& a : draft->adjusted)
                notes.add (juce::String::fromUTF8 (a.c_str()));
            if (notes.isEmpty())
                notes.add ("Your colours were kept as you gave them.");
            g.drawFittedText (notes.joinIntoString (" "), preview.removeFromTop (30), juce::Justification::topLeft, 2);

            // A sample button in the draft's colours, so the signal and its label can be judged.
            auto sample = previewArea.withTrimmedLeft (previewArea.getWidth() - 120).removeFromTop (size::controlHeight).toFloat();
            g.setColour (accent);
            g.fillRoundedRectangle (sample, size::radiusSmall);
            g.setColour (onAccent);
            g.setFont (font (type::label, Weight::medium));
            g.drawText ("Play", sample, juce::Justification::centred);
        }

        // Icons
        {
            auto title = iconsArea.withY (iconsArea.getY() - 20 - space::sm).withHeight (20);
            sectionTitle (title, "Icons", "Your 48 instrument icons, drawn in each family's colour. They show on tracks, mixer strips, the rack, routing, chains and the sample library.");
        }
        const auto all = model::icons::all();
        for (size_t i = 0; i < all.size(); ++i)
        {
            const auto cell = iconCell (i).toFloat();
            g.setColour (colour::control);
            g.fillRoundedRectangle (cell, size::radiusSmall);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (cell.reduced (0.5f), size::radiusSmall, 1.0f);
            drawInstrumentIcon (g, all[i], cell.withSizeKeepingCentre (22.0f, 22.0f));
        }
        // Family key under the icons
        auto key = juce::Rectangle<int> (iconsArea.getX(), iconCell (all.size() - 1).getBottom() + space::md, iconsArea.getWidth(), 16);
        g.setFont (font (type::caption));
        for (const auto f : { model::icons::Family::vocals, model::icons::Family::drums, model::icons::Family::guitars, model::icons::Family::keys,
                              model::icons::Family::synths, model::icons::Family::bass, model::icons::Family::strings, model::icons::Family::brass,
                              model::icons::Family::winds })
        {
            const juce::String name (model::icons::familyName (f));
            g.setColour (familyColour (f));
            g.fillEllipse (key.removeFromLeft (8).toFloat().withSizeKeepingCentre (8.0f, 8.0f));
            key.removeFromLeft (space::xs + 2);
            g.setColour (colour::textDim);
            const auto w = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), name) + space::lg;
            g.drawText (name, key.removeFromLeft (w), juce::Justification::centredLeft);
        }
    }

    void LooksView::mouseDown (const juce::MouseEvent& e)
    {
        for (size_t i = 0; i < looks().size() && i < static_cast<size_t> (columns * rows); ++i)
            if (cardArea (i).contains (e.getPosition()))
            {
                if (onUseLook)
                    onUseLook (looks()[i].id);
                repaint();
                return;
            }
    }

    void LooksView::mouseMove (const juce::MouseEvent& e)
    {
        juce::String tip;
        for (size_t i = 0; i < looks().size() && i < static_cast<size_t> (columns * rows); ++i)
            if (cardArea (i).contains (e.getPosition()))
                tip = looks()[i].name + ": " + looks()[i].mood;
        const auto all = model::icons::all();
        for (size_t i = 0; i < all.size(); ++i)
            if (iconCell (i).contains (e.getPosition()))
                tip = juce::String (std::string (all[i].name)) + " (" + model::icons::familyName (all[i].family) + ")";
        setTooltip (tip);
        setMouseCursor (tip.isNotEmpty() && ! iconsArea.contains (e.getPosition()) ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }
}
