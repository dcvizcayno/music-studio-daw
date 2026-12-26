#pragma once

#include "RoutingLanesEdit.h"
#include "RoutingLanesModel.h"
#include "../ui/Widgets.h"

#include <functional>
#include <memory>

/** The Lanes mode of the Routing view: one lane per channel, read left to right, with the shared
    return and the master docked below. Private to RoutingView. Selecting, searching and folding never
    touch the song; edits happen only through Editor, from a menu, a level or the lane's M and S. All of
    its own state lives in memory for the open song. */
namespace ms::app::lanes
{
    namespace metric
    {
        inline constexpr int minWidth = 760;      ///< narrower than this scrolls sideways
        inline constexpr int gutter = 22;         ///< room for a rail on each side
        inline constexpr int pad = 8;
        inline constexpr int line = 15, titleLine = 18, chip = 20, chipGap = 4;
        inline constexpr int cardGap = 6, headingHeight = 24, laneGap = 6, dockedRow = 28;
        inline constexpr int corridorIn = 26, corridorOut = 40, corridorEnd = 18, chainGap = 20;
        inline constexpr int target = 24;         ///< smallest hit area
    }

    [[nodiscard]] inline int textWidth (const juce::Font& f, const juce::String& t)
    {
        return static_cast<int> (std::ceil (juce::GlyphArrangement::getStringWidth (f, t)));
    }

    [[nodiscard]] inline juce::Font chipFont() { return ui::font (ui::type::caption); }

    /** Measuring text is the slow part of a relayout, and the same effect names repeat in every lane.
        Message thread only, like everything that lays out a view. */
    [[nodiscard]] inline int chipTextWidth (const juce::String& t)
    {
        static std::map<juce::String, int> known;
        if (const auto it = known.find (t); it != known.end())
            return it->second;
        if (known.size() > 4096)
            known.clear();
        return known[t] = textWidth (chipFont(), t);
    }

    /** Left-to-right, top-to-bottom chip boxes inside `width`, from (0, 0). */
    [[nodiscard]] inline std::vector<juce::Rectangle<int>> flow (const std::vector<Chip>& chips, int width)
    {
        std::vector<juce::Rectangle<int>> out;
        int x = 0, y = 0;
        for (const auto& c : chips)
        {
            const auto w = std::min (width, chipTextWidth (c.text + (c.off ? "  OFF" : "")) + 14);
            if (x > 0 && x + w > width) { x = 0; y += metric::chip + metric::chipGap; }
            out.push_back ({ x, y, w, metric::chip });
            x += w + metric::chipGap;
        }
        return out;
    }

    [[nodiscard]] inline int flowHeight (const std::vector<Chip>& chips, int width)
    {
        const auto r = flow (chips, width);
        return r.empty() ? 0 : r.back().getBottom();
    }

    /** In Compact FX a wide send card needs one line: its effect count follows its name. */
    [[nodiscard]] inline bool summaryInline (const Card& c, int width, bool showChips) { return c.send && ! showChips && width >= 330; }

    [[nodiscard]] inline int cardHeight (const Card& c, int width, bool expanded)
    {
        const auto inner = width - 2 * metric::pad;
        const bool showChips = expanded && ! c.chips.empty();
        return 10 + metric::titleLine + c.lines.size() * metric::line
             + (showChips ? flowHeight (c.chips, inner) + 4 : c.summary.isNotEmpty() && ! summaryInline (c, width, showChips) ? metric::line : 0);
    }

    inline void drawChips (juce::Graphics& g, const std::vector<Chip>& chips, juce::Point<int> origin, int width, juce::Colour ground)
    {
        using namespace ui;
        const auto boxes = flow (chips, width);
        g.setFont (chipFont());
        for (size_t i = 0; i < boxes.size(); ++i)
        {
            const auto r = (boxes[i] + origin).toFloat();
            const auto fill = ground.interpolatedWith (colour::panel, 0.6f);
            g.setColour (fill);
            g.fillRoundedRectangle (r, size::radiusSmall);
            if (chips[i].off || chips[i].warn)
            {
                g.setColour ((chips[i].warn ? colour::warning : colour::lineStrong));
                g.drawRoundedRectangle (r.reduced (0.5f), size::radiusSmall, 1.0f);
            }
            g.setColour (legible (chips[i].off ? colour::textDim : colour::text, fill));
            g.drawText (chips[i].text + (chips[i].off ? "  OFF" : ""), r.reduced (7.0f, 0.0f), juce::Justification::centredLeft, true);
        }
    }

    /** Where an expanded card's chips go. */
    [[nodiscard]] inline std::vector<juce::Rectangle<int>> chipBoxes (const Card& c, juce::Rectangle<int> card)
    {
        const auto origin = card.reduced (metric::pad, 5).getPosition().translated (0, metric::titleLine + c.lines.size() * metric::line + 2);
        auto boxes = flow (c.chips, card.getWidth() - 2 * metric::pad);
        for (auto& b : boxes) b += origin;
        return boxes;
    }

    /** The part of a send card that shows, and changes, its level. */
    [[nodiscard]] inline juce::Rectangle<int> levelBox (const Card& c, juce::Rectangle<int> card)
    {
        const auto w = juce::jlimit (metric::target, std::max (metric::target, card.getWidth() / 2 + 6), textWidth (ui::monoFont (ui::type::caption), c.level) + metric::pad + 8);
        return { card.getRight() - w - 2, card.getY() + 2, w, metric::target };
    }

    /** One card. `highlight` marks every place the selected channel appears. */
    inline void drawCard (juce::Graphics& g, juce::Rectangle<int> r, const Card& c, bool expanded, bool highlight, bool cursor,
                          juce::Colour stripe, int reserveRight = 0)
    {
        using namespace ui;
        const auto area = r.toFloat();
        const auto fill = c.send ? colour::control.interpolatedWith (colour::warning, 0.10f) : colour::control;
        g.setColour (fill);
        g.fillRoundedRectangle (area, size::radius);
        if (! stripe.isTransparent())
        {
            juce::Graphics::ScopedSaveState save (g);
            juce::Path clip;
            clip.addRoundedRectangle (area, size::radius);
            g.reduceClipRegion (clip);
            g.setColour (stripe);
            g.fillRect (area.withWidth (3.0f));
        }
        g.setColour (highlight || cursor ? colour::accent : c.send ? colour::warning.withAlpha (0.45f) : colour::lineStrong);
        g.drawRoundedRectangle (area.reduced (0.5f), size::radius, cursor ? 2.0f : highlight ? 1.5f : 1.0f);

        auto in = r.reduced (metric::pad, 5);
        auto top = in.removeFromTop (metric::titleLine);
        top.removeFromRight (reserveRight);
        if (c.level.isNotEmpty())
        {
            g.setFont (monoFont (type::caption));
            g.setColour (legible (c.inactive ? colour::textDim : colour::warning, fill));
            g.drawText (c.level, top.removeFromRight (std::min (top.getWidth() / 2, textWidth (g.getCurrentFont(), c.level) + 2)), juce::Justification::centredRight, true);
            top.removeFromRight (space::sm);
        }
        if (c.number.isNotEmpty())
        {
            g.setFont (monoFont (type::label));
            g.setColour (legible (stripe.isTransparent() ? (c.send ? colour::warning : colour::textDim) : stripe, fill));
            g.drawText (c.number, top.removeFromLeft (textWidth (g.getCurrentFont(), c.number) + 6), juce::Justification::centredLeft, false);
        }
        g.setFont (font (type::label, Weight::semibold));
        g.setColour (legible (c.inactive ? colour::textDim : colour::text, fill));
        const bool showChips = expanded && ! c.chips.empty(), inlined = summaryInline (c, r.getWidth(), showChips);
        const auto titleWidth = std::min (inlined ? top.getWidth() * 2 / 3 : top.getWidth(), textWidth (g.getCurrentFont(), c.title) + 2);
        g.drawText (c.title, top.removeFromLeft (titleWidth), juce::Justification::centredLeft, true);
        if (inlined)
        {
            g.setFont (font (type::caption));
            g.setColour (legible (colour::textDim, fill));
            g.drawText (c.summary, top.withTrimmedLeft (space::md), juce::Justification::centredLeft, true);
        }

        auto text = [&] (const juce::String& t)
        {
            g.setColour (legible (colour::textDim, fill));
            g.setFont (font (type::caption));
            g.drawText (t, in.removeFromTop (metric::line), juce::Justification::centredLeft, true);
        };
        if (! showChips && ! inlined && c.summary.isNotEmpty()) text (c.summary);
        for (const auto& l : c.lines) text (l);
        if (showChips)
            drawChips (g, c.chips, chipBoxes (c, r).front().getPosition(), in.getWidth(), fill);
    }

    inline void cable (juce::Graphics& g, std::initializer_list<juce::Point<float>> points, juce::Colour c, bool dashed, bool strong, bool head = true)
    {
        juce::Path p;
        bool first = true;
        juce::Point<float> last, before;
        for (const auto& pt : points)
        {
            if (first) p.startNewSubPath (pt); else p.lineTo (pt);
            before = first ? pt : last;
            last = pt;
            first = false;
        }
        const float width = strong ? 2.4f : 1.5f;
        g.setColour (c);
        if (dashed)
        {
            const float dash[] { 4.0f, 3.0f };
            juce::Path d;
            juce::PathStrokeType (width).createDashedStroke (d, p, dash, 2);
            g.fillPath (d);
        }
        else
            g.strokePath (p.createPathWithRoundedCorners (4.0f), juce::PathStrokeType (width));
        if (head)
        {
            const auto dir = last - before;
            const auto len = std::max (0.001f, dir.getDistanceFromOrigin());
            const auto u = dir / len;
            const juce::Point<float> side { -u.y, u.x };
            juce::Path t;
            t.addTriangle (last, last - u * 6.0f + side * 3.5f, last - u * 6.0f - side * 3.5f);
            g.fillPath (t);
        }
    }

    class LanesView;

    /** The 24 x 24 fold control of one lane. */
    class FoldButton final : public juce::Button
    {
    public:
        FoldButton() : juce::Button ("Fold") {}
        void paintButton (juce::Graphics& g, bool over, bool) override
        {
            using namespace ui;
            const auto r = getLocalBounds().toFloat().reduced (1.0f);
            if (over)
            {
                g.setColour (colour::controlHover);
                g.fillRoundedRectangle (r, size::radiusSmall);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, size::radiusSmall, 2.0f);
            }
            const auto c = r.getCentre();
            juce::Path p;
            const float s = getToggleState() ? -2.5f : 2.5f;
            p.startNewSubPath (c.x - 4.5f, c.y - s);
            p.lineTo (c.x, c.y + s);
            p.lineTo (c.x + 4.5f, c.y - s);
            g.setColour (colour::text);
            g.strokePath (p, juce::PathStrokeType (1.6f));
        }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }
    };

    /** One lane: its cards, the cables between them and its stretch of the two rails. */
    class Lane final : public juce::Component, public juce::TooltipClient
    {
    public:
        explicit Lane (LanesView&);
        void show (const Row& row, bool expanded, bool leftRail, bool rightRail);
        /** Lays the lane out for a width and returns the height it needs. */
        int arrange (int width);
        [[nodiscard]] const Row& data() const noexcept { return row; }
        [[nodiscard]] bool isExpanded() const noexcept { return expanded; }
        /** Everything selectable in the lane, in reading order, with its box. */
        struct Spot { const Card* card; juce::Rectangle<int> box; };
        [[nodiscard]] std::vector<Spot> spots() const;
        void setCursor (int spot);

        // Editing. None of it applies to the Routing Library.
        [[nodiscard]] juce::Rectangle<int> levelBoxOf (int spot) const;   ///< in the lane; empty when the spot has no level
        [[nodiscard]] juce::Rectangle<int> toolBox (int tool) const;      ///< 0 mute, 1 solo, 2 menu; empty when there is no room
        [[nodiscard]] juce::PopupMenu menuAt (int spot, juce::Point<int> pos = { -1, -1 });
        void showMenuAt (int spot, juce::Rectangle<int> area, juce::Point<int> pos = { -1, -1 });

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseEnter (const juce::MouseEvent& e) override { mouseMove (e); }
        void mouseExit (const juce::MouseEvent&) override { if (std::exchange (hovering, false)) repaint(); }
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void focusGained (FocusChangeType) override;
        void focusLost (FocusChangeType) override { cursor = -1; repaint(); }
        juce::String getTooltip() override;
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

        FoldButton fold;

    private:
        [[nodiscard]] int spotAt (juce::Point<int>) const;
        [[nodiscard]] int levelAt (juce::Point<int>) const;
        [[nodiscard]] model::Id effectAt (juce::Point<int>) const;
        [[nodiscard]] bool showsTools() const;

        LanesView& owner;
        Row row;
        bool hovering = false;
        bool expanded = false, railLeft = false, railRight = false;
        int cursor = -1;
        juce::Rectangle<int> frame, sourceBox, insertBox, soundsBox, moreBox;
        std::vector<juce::Rectangle<int>> pathBoxes, sendBoxes, dockedBoxes;
    };

    /** A fixed card below the lanes. */
    class DockCard final : public juce::Component, public juce::TooltipClient
    {
    public:
        explicit DockCard (LanesView& v) : owner (v) { setWantsKeyboardFocus (true); }
        void show (const Card&, const juce::String& caption, const juce::Colour& token);
        [[nodiscard]] const Card& data() const noexcept { return card; }
        [[nodiscard]] int heightFor (int width, bool expanded) const;
        void setSlim (bool s) { slim = s; }
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void showMenu (juce::Rectangle<int> area);
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }
        juce::String getTooltip() override { return card.full + (card.channel >= 0 ? ". Right-click to edit" : ""); }
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    private:
        LanesView& owner;
        Card card;
        juce::String caption;
        const juce::Colour* tintToken = &ui::colour::textDim;
        bool slim = false;
    };

    class LanesView final : public juce::Component
    {
    public:
        explicit LanesView (Studio& s) : studio (s), edits (s, *this)
        {
            using namespace ui;
            addAndMakeVisible (content);
            content.onChange = [this] (int i) { setLibrary (i == 1); };
            compactButton.setClickingTogglesState (false);
            compactButton.onClick = [this] { state.expandedByDefault = ! state.expandedByDefault; relayout (true); };
            expandButton.onClick = [this] { foldAll (true); };
            collapseButton.onClick = [this] { foldAll (false); };
            previousButton.onClick = [this] { step (-1); };
            nextButton.onClick = [this] { step (1); };
            for (auto* b : { &compactButton, &expandButton, &collapseButton, &previousButton, &nextButton })
            {
                b->setFlat (true);
                addAndMakeVisible (*b);
            }
            compactButton.setLabel ("Compact FX");
            expandButton.setLabel ("Expand all");
            collapseButton.setLabel ("Collapse all");

            search.setTitle ("Search lanes");
            search.setFont (font (type::label));
            refreshColours();
            search.setTooltip ("Name, channel number, role, bus, return or effect. Escape clears it");
            search.onTextChange = [this] { setQuery (search.getText()); };
            search.onEscapeKey = [this] { search.setText ({}, true); };
            search.onReturnKey = [this] { step (1); };
            addAndMakeVisible (search);

            picker.setTitle ("Go to lane");
            picker.setTextWhenNothingSelected ("Go to lane");
            picker.onChange = [this] { pickedLane(); };
            outputs.setTitle ("Buses and outputs");
            outputs.setTextWhenNothingSelected ("Buses & outputs");
            outputs.onChange = [this] { pickedOutput(); };
            for (auto* b : { &picker, &outputs })
                addAndMakeVisible (*b);

            viewport.setViewedComponent (&canvas, false);
            viewport.setScrollBarThickness (10);
            addAndMakeVisible (viewport);
            for (auto* d : { &returnDock, &masterDock, &outputsDock })
                addChildComponent (*d);
        }

        /** A different song is open: nothing seen in the last one may carry over. */
        void songChanged()
        {
            edits.forget();
            state = {};
            library = false;
            content.setSelected (0);
            search.setText ({}, false);
            projection = {};
            lanes.clear();
            viewport.setViewPosition (0, 0);
        }

        /** Reads the song again. Does nothing visible when no route, name, effect or level changed. */
        void refresh()
        {
            ++projections;
            auto next = projectSong (studio.project(), host());
            ground = groundKey();
            if (next == projection && ! lanes.isEmpty())
                return;
            const bool sameLanes = edits.isDragging() && next.ids == projection.ids && next.rows.size() == projection.rows.size();
            projection = std::move (next);
            if (! sameLanes || ! updateLanes())
                relayout (true);
        }

        /** The song's edits, made only when asked. */
        [[nodiscard]] Editor& editor() noexcept { return edits; }
        void showMenu (juce::PopupMenu menu, juce::Rectangle<int> screenArea)
        {
            if (menu.getNumItems() > 0)
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (screenArea).withDeletionCheck (*this));
        }
        /** The wheel changes a level only on the selected lane, and not while it is still scrolling the lanes. */
        [[nodiscard]] bool wheelMayEdit (const juce::String& id) const { return ! library && id == state.selected && juce::Time::getMillisecondCounter() - lastScroll > 400; }

        /** Called on the UI timer: only looks for things that change without a song edit. */
        void tick()
        {
            if (++ticks % 24 == 0 && groundKey() != ground)
                refresh();
        }

        // What it shows (also read by tests) ---------------------------------------------
        [[nodiscard]] const Projection& shown() const noexcept { return projection; }
        [[nodiscard]] bool isLibrary() const noexcept { return library; }
        [[nodiscard]] const LibraryStats& libraryStats() { (void) rows (true); return stats; }
        [[nodiscard]] const std::vector<Row>& rows (bool wantLibrary)
        {
            if (wantLibrary && libraryData.empty())
                libraryData = libraryRows (&stats);
            return wantLibrary ? libraryData : projection.rows;
        }
        [[nodiscard]] int laneCount() const noexcept { return lanes.size(); }
        [[nodiscard]] Lane* lane (int i) const { return lanes[i]; }
        [[nodiscard]] Lane* laneFor (const juce::String& id) const
        {
            for (auto* l : lanes) if (l->data().id == id) return l;
            return nullptr;
        }
        [[nodiscard]] const juce::String& selectedId() const noexcept { return state.selected; }
        [[nodiscard]] int selectedChannel() const noexcept { return selectedNow; }
        [[nodiscard]] juce::String statusText() const { return status; }
        [[nodiscard]] juce::Viewport& scroller() noexcept { return viewport; }
        [[nodiscard]] DockCard& dockedReturn() noexcept { return returnDock; }
        [[nodiscard]] DockCard& dockedMaster() noexcept { return masterDock; }
        [[nodiscard]] int projectionCount() const noexcept { return projections; }
        [[nodiscard]] int layoutCount() const noexcept { return layouts; }

        // What it can do -------------------------------------------------------------------
        void setLibrary (bool on)
        {
            if (library == on) return;
            library = on;
            content.setSelected (on ? 1 : 0);
            viewport.setViewPosition (0, 0);
            relayout (true);
        }
        void setQuery (const juce::String& q)
        {
            if (state.query == q) return;
            const bool cleared = q.trim().isEmpty() && state.query.trim().isNotEmpty();
            state.query = q;
            if (search.getText() != q) search.setText (q, false);
            relayout (true);
            if (cleared && laneFor (state.selected) != nullptr) reveal (state.selected);
            else viewport.setViewPosition (0, 0);
        }
        void foldAll (bool open)
        {
            state.exceptions.clear();
            state.expandedByDefault = open;
            relayout (true);
        }
        void setExpanded (const juce::String& id, bool open)
        {
            state.exceptions[id] = open;
            relayout (true);
        }
        [[nodiscard]] bool isExpanded (const juce::String& id) const
        {
            const auto it = state.exceptions.find (id);
            return it != state.exceptions.end() ? it->second : state.expandedByDefault;
        }
        [[nodiscard]] bool expandedByDefault() const noexcept { return state.expandedByDefault; }

        /** Selects a channel (or a library row) everywhere it is drawn. Never solos, mutes or plays. */
        void select (const juce::String& id)
        {
            state.selected = id;
            afterSelection();
        }
        void selectChannel (int channel)
        {
            if (channel >= 0 && channel < static_cast<int> (projection.ids.size()))
                select (projection.ids[static_cast<size_t> (channel)]);
        }
        /** Selects the channel and scrolls to its own lane, or to its fixed card. */
        void goTo (int channel, bool focus = true)
        {
            if (library || channel < 0 || channel >= static_cast<int> (projection.ids.size())) return;
            const auto id = projection.ids[static_cast<size_t> (channel)];
            const bool docked = channel == 0 || channel == projection.dockedReturn;
            if (! docked && laneFor (id) == nullptr && state.query.isNotEmpty())
                setQuery ({});
            select (id);
            if (docked)
            {
                if (auto& d = channel == 0 ? masterDock : returnDock; focus && d.isShowing()) d.grabKeyboardFocus();
                return;
            }
            reveal (id);
            if (auto* l = laneFor (id); l != nullptr && focus && l->isShowing()) l->grabKeyboardFocus();
        }
        [[nodiscard]] model::Id effectId (int channel, int slot) const
        {
            const auto& mixer = studio.project().mixer;
            if (channel < 0 || channel >= static_cast<int> (mixer.size())) return model::invalidId;
            const auto& fx = mixer[static_cast<size_t> (channel)].effects;
            return slot >= 0 && slot < static_cast<int> (fx.size()) ? fx[static_cast<size_t> (slot)].id : model::invalidId;
        }
        /** Next or previous visible lane, wrapping round. */
        void step (int by)
        {
            const auto n = lanes.size();
            if (n == 0) return;
            int at = -1;
            for (int i = 0; i < n; ++i)
                if (lanes[i]->data().id == state.selected) at = i;
            const auto next = at < 0 ? (by > 0 ? 0 : n - 1) : ((at + by) % n + n) % n;
            const auto id = lanes[next]->data().id;
            select (id);
            reveal (id);
            if (auto* l = laneFor (id); l != nullptr && l->isShowing() && ! search.hasKeyboardFocus (true)) l->grabKeyboardFocus();
        }
        void reveal (const juce::String& id)
        {
            const auto* l = laneFor (id);
            if (l == nullptr) return;
            const auto top = l->getY(), bottom = l->getBottom(), view = viewport.getViewPositionY(), h = viewport.getViewHeight();
            if (top < view || bottom - top > h) viewport.setViewPosition (viewport.getViewPositionX(), top);
            else if (bottom > view + h)         viewport.setViewPosition (viewport.getViewPositionX(), bottom - h);
        }

        void resized() override
        {
            using namespace ui;
            auto r = getLocalBounds();
            const int gap = space::xs, h = 26;
            const bool oneRow = getWidth() >= 1240;
            auto first = r.removeFromTop (h + 8).reduced (space::sm, 4);
            auto second = oneRow ? first : r.removeFromTop (h + 4).reduced (space::sm, 0).withHeight (h);
            const bool narrow = getWidth() < 640;
            auto put = [gap] (juce::Rectangle<int>& row, juce::Component& c, int w) { c.setBounds (row.removeFromLeft (std::min (w, std::max (0, row.getWidth())))); row.removeFromLeft (gap); };
            compactButton.setLabel (narrow ? "Compact" : "Compact FX");
            expandButton.setLabel (narrow ? "Expand" : "Expand all");
            collapseButton.setLabel (narrow ? "Collapse" : "Collapse all");
            put (first, content, narrow ? 230 : 320);
            first.removeFromLeft (gap);
            put (first, compactButton, narrow ? 84 : 104);
            put (first, expandButton, narrow ? 78 : 94);
            put (first, collapseButton, narrow ? 84 : 104);
            auto& row = oneRow ? first : second;
            if (oneRow) row.removeFromLeft (space::sm);
            const auto rest = row.getWidth() - 2 * (metric::target + 4) - 4 * gap;
            put (row, search, std::min (240, rest * 4 / 10));
            put (row, picker, std::min (200, rest * 3 / 10));
            put (row, previousButton, metric::target + 4);
            put (row, nextButton, metric::target + 4);
            put (row, outputs, std::min (190, rest * 3 / 10));

            footer = r.removeFromBottom (size::statusBarHeight);
            layoutDock (r);
            columns = r.getHeight() > 180 ? r.removeFromTop (22) : juce::Rectangle<int>();
            viewport.setBounds (r);
            relayout (false);
        }

        void paint (juce::Graphics& g) override
        {
            using namespace ui;
            g.fillAll (colour::panel);
            if (! columns.isEmpty())
            {
                g.setColour (colour::hairline);
                g.drawHorizontalLine (columns.getBottom() - 1, 0.0f, static_cast<float> (getWidth()));
                g.setFont (font (type::caption, Weight::semibold));
                g.setColour (legible (colour::textDim, colour::panel));
                const auto c = columnsFor (canvas.getWidth());
                const auto dx = -viewport.getViewPositionX();
                g.drawText (library ? "ROLE" : "CHANNEL", c.source.withY (columns.getY()).withHeight (22).translated (dx, 0), juce::Justification::centredLeft);
                g.drawText ("INSERTS", c.inserts.withY (columns.getY()).withHeight (22).translated (dx, 0), juce::Justification::centredLeft);
                g.drawText ("OUTPUT AND SENDS", c.right.withY (columns.getY()).withHeight (22).translated (dx, 0), juce::Justification::centredLeft);
            }
            if (lanes.isEmpty())
            {
                g.setColour (legible (colour::textDim, colour::panel));
                g.setFont (font (type::body));
                g.drawText (state.query.trim().isNotEmpty() ? "Nothing matches \"" + state.query.trim() + "\". Press Escape in the search box to clear it."
                                                            : juce::String ("This song has no mixer channels yet."),
                            viewport.getBounds(), juce::Justification::centred, true);
            }
            paintDock (g);

            auto f = footer.reduced (space::md, 0);
            g.setColour (colour::hairline);
            g.drawHorizontalLine (footer.getY(), 0.0f, static_cast<float> (getWidth()));
            g.setFont (font (type::caption));
            const auto ink = legible (colour::textDim, colour::panel);
            if (getWidth() >= 900)
            {
                auto legend = f.removeFromRight (250);
                const auto y = static_cast<float> (legend.getCentreY());
                auto item = [&] (const juce::String& t, juce::Colour c, bool dashed, int w)
                {
                    auto cell = legend.removeFromLeft (w);
                    const auto x = static_cast<float> (cell.getX());
                    cable (g, { { x, y }, { x + 22.0f, y } }, c, dashed, false, false);
                    g.setColour (ink);
                    g.drawText (t, cell.withTrimmedLeft (28), juce::Justification::centredLeft, false);
                };
                item ("Output", railOut(), false, 80);
                item ("Send", railSend(), true, 70);
                g.drawText (u8 ("OFF \xc2\xb7 bypassed"), legend, juce::Justification::centredLeft, false);
                f.removeFromRight (space::md);
            }
            g.setColour (ink);
            g.drawText (status, f, juce::Justification::centredLeft, true);
        }

        void lookAndFeelChanged() override { refreshColours(); }
        void refreshColours()
        {
            search.setTextToShowWhenEmpty ("Find a sound, bus or effect", ui::colour::textDim);
            search.applyColourToAllText (ui::colour::text);
            repaint();
        }

        struct Columns { juce::Rectangle<int> source, inserts, right; };
        [[nodiscard]] static Columns columnsFor (int width)
        {
            const auto inner = juce::Rectangle<int> (metric::gutter, 0, std::max (0, width - 2 * metric::gutter), 1).reduced (metric::pad + 2, 0);
            const auto w = inner.getWidth();
            const auto source = juce::jlimit (150, 240, w * 20 / 100), inserts = juce::jlimit (210, 460, w * 30 / 100);
            Columns c;
            auto r = inner;
            c.source = r.removeFromLeft (source);
            r.removeFromLeft (metric::corridorIn);
            c.inserts = r.removeFromLeft (inserts);
            r.removeFromLeft (metric::corridorOut);
            r.removeFromRight (metric::corridorEnd);
            c.right = r;
            return c;
        }
        [[nodiscard]] static juce::Colour railOut() { return legible (ui::colour::success, ui::colour::panel, 3.0f); }
        [[nodiscard]] static juce::Colour railSend() { return legible (ui::colour::warning, ui::colour::panel, 3.0f); }

    private:
        struct State
        {
            bool expandedByDefault = false;            ///< Compact FX is on for a song just opened
            std::map<juce::String, bool> exceptions;   ///< lanes folded or opened by hand
            juce::String query, selected;
        };

        [[nodiscard]] Host host() const
        {
            const auto& player = studio.player();
            return { player.deviceOutputPairs(), [&player] (model::Id id) { return player.effectPlugin (id) != nullptr; } };
        }
        /** Output pairs and loaded plugins, which can change with no edit to the song. */
        [[nodiscard]] juce::String groundKey() const
        {
            const auto h = host();
            juce::String k (h.devicePairs);
            for (const auto& m : studio.project().mixer)
                for (const auto& e : m.effects)
                    if (e.isPlugin()) k << (h.pluginLoaded (e.id) ? "+" : "-");
            return k;
        }

        void afterSelection()
        {
            selectedNow = noChannel;
            for (size_t c = 0; c < projection.ids.size(); ++c)
                if (projection.ids[c] == state.selected) selectedNow = static_cast<int> (c);
            for (auto* l : lanes) l->repaint();
            for (auto* d : { &returnDock, &masterDock, &outputsDock }) d->repaint();
            updateStatus();
            picker.setSelectedId (0, juce::dontSendNotification);
            const auto& all = rows (library);
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].id == state.selected && (all[i].source || library)) picker.setSelectedId (static_cast<int> (i) + 1, juce::dontSendNotification);
            const bool shared = ! library && selectedNow >= 0 && picker.getSelectedId() == 0;
            outputs.setSelectedId (shared ? selectedNow + 1 : 0, juce::dontSendNotification);
        }

        /** While a level is dragged only card texts change: no lane is added, moved or resized. */
        bool updateLanes()
        {
            const bool hasReturn = projection.dockedReturn != noChannel;
            for (auto* l : lanes)
            {
                const auto r = std::find_if (projection.rows.begin(), projection.rows.end(), [l] (const Row& x) { return x.id == l->data().id; });
                if (r == projection.rows.end()) return false;
                auto next = *r;
                next.heading = l->data().heading;
                if (next == l->data()) continue;
                l->show (next, l->isExpanded(), hasReturn, true);
                if (l->arrange (l->getWidth()) != l->getHeight()) return false;
            }
            returnDock.show (projection.returnCard, projection.returnCard.number + dot() + "SHARED RETURN", ui::colour::warning);
            return true;
        }

        void updateStatus()
        {
            const auto& all = rows (library);
            auto count = [] (const auto& list, bool source) { return std::count_if (list.begin(), list.end(), [source] (const Row& r) { return r.source == source; }); };
            int seen[2] { 0, 0 };
            for (auto* l : lanes) ++seen[l->data().source ? 1 : 0];
            if (library)
                status = juce::String (lanes.size()) + " of " + juce::String (all.size()) + " rows" + dot() + juce::String (stats.sounds) + " sounds" + dot()
                       + juce::String (stats.factoryRoles) + " roles and " + juce::String (stats.previewRoles) + " planned" + dot() + "Reference only: nothing here changes the song";
            else
                status = juce::String (seen[1]) + " of " + juce::String (count (all, true)) + " sources" + dot()
                       + (count (all, false) > 0 ? juce::String (seen[0]) + " of " + juce::String (count (all, false)) + " buses and returns" + dot() : juce::String()) + juce::String (projection.inserts) + " inserts" + dot()
                       + juce::String (projection.sendCount) + " sends";
            if (! library && selectedNow >= 0)
            {
                if (selectedNow == 0) status << dot() << "Master";
                else if (selectedNow == projection.dockedReturn) status << dot() << projection.returnCard.number << " " << projection.returnCard.title;
                for (const auto& r : all)
                    if (r.channel == selectedNow)
                    {
                        status << dot() << r.number << " " << r.title;
                        for (const auto& c : r.path) status << arrow() << c.title;
                        if (r.pathMore.isNotEmpty()) status << " " << r.pathMore;
                        if (! r.path.empty() && r.path.back().channel > 0 && r.path.back().reachesMaster) status << arrow() << "Master";
                    }
            }
            repaint (footer);
        }

        void fillPickers()
        {
            picker.clear (juce::dontSendNotification);
            outputs.clear (juce::dontSendNotification);
            const auto& all = rows (library);
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].source || library)
                    picker.addItem ((library ? juce::String() : all[i].number + "  ") + all[i].title, static_cast<int> (i) + 1);
            if (library) { outputs.setEnabled (false); return; }
            outputs.setEnabled (true);
            outputs.addItem ("00  Master", 1);
            for (int c = 1; c < projection.channels; ++c)
                if (c == projection.dockedReturn || std::any_of (all.begin(), all.end(), [c] (const Row& r) { return r.channel == c && ! r.source; }))
                    outputs.addItem (twoDigits (c) + "  " + projection.names[static_cast<size_t> (c)], c + 1);
        }
        void pickedLane()
        {
            const auto i = static_cast<size_t> (picker.getSelectedId() - 1);
            const auto& all = rows (library);
            if (picker.getSelectedId() <= 0 || i >= all.size()) return;
            const auto id = all[i].id;
            if (laneFor (id) == nullptr) setQuery ({});
            select (id);
            reveal (id);
            if (auto* l = laneFor (id); l != nullptr && l->isShowing()) l->grabKeyboardFocus();
        }
        void pickedOutput() { if (const auto id = outputs.getSelectedId(); id > 0) goTo (id - 1); }

        /** Matches lanes to rows (reusing the components that already show the same row) and stacks them. */
        void relayout (bool dataChanged)
        {
            if (inRelayout) return;
            const juce::ScopedValueSetter<bool> guard (inRelayout, true);
            ++layouts;
            const auto& all = rows (library);
            if (dataChanged)
            {
                juce::OwnedArray<Lane> old;
                old.swapWith (lanes);
                juce::String group;
                const bool hasReturn = ! library && projection.dockedReturn != noChannel;
                for (const auto& r : all)
                {
                    if (! matches (r.keywords, state.query)) continue;
                    Lane* l = nullptr;
                    for (int i = 0; i < old.size(); ++i)
                        if (old[i]->data().id == r.id) { l = old.removeAndReturn (i); break; }
                    if (l == nullptr) { l = new Lane (*this); canvas.addAndMakeVisible (l); }
                    auto shownRow = r;
                    if (state.query.trim().isNotEmpty())   // a filtered group still needs its name
                        shownRow.heading = lanes.isEmpty() || lanes.getLast()->data().group != r.group ? r.group : juce::String();
                    lanes.add (l);
                    l->show (shownRow, isExpanded (r.id), hasReturn, true);
                    l->setExplicitFocusOrder (lanes.size());
                }
                fillPickers();
                compactButton.setToggleState (! state.expandedByDefault, juce::dontSendNotification);
                if (! library)
                {
                    returnDock.show (projection.returnCard, projection.returnCard.number + dot() + "SHARED RETURN", ui::colour::warning);
                    masterDock.show (projection.master, u8 ("00 \xc2\xb7 OUT 1/2"), ui::colour::accent);
                    Card o;
                    o.title = "Outputs";
                    o.summary = plural (projection.intoMaster, "channel feeds", "channels feed") + " Master";
                    for (const auto& h : projection.hardware) o.lines.add (h.title + ": " + h.level + (h.inactive ? " (device has no such output)" : ""));
                    o.full = o.summary + ". " + (o.lines.isEmpty() ? juce::String ("Nothing goes straight to a device output") : o.lines.joinIntoString (". "));
                    outputsDock.show (o, {}, ui::colour::success);
                }
                else
                {
                    Card m;
                    m.number = "00";
                    m.title = "Master";
                    m.summary = "every role ends here";
                    m.full = "Every role in the library ends at Master";
                    masterDock.show (m, {}, ui::colour::accent);
                }
                returnDock.setVisible (hasReturn);
                masterDock.setVisible (true);
                outputsDock.setVisible (! library);
                afterSelection();
                if (! getLocalBounds().isEmpty())
                {
                    auto r = getLocalBounds();   // the dock's height follows its cards
                    r.setTop (columns.isEmpty() ? viewport.getY() : columns.getY());
                    r.setBottom (footer.getY());
                    layoutDock (r);
                    columns = r.getHeight() > 180 ? r.removeFromTop (22) : juce::Rectangle<int>();
                    viewport.setBounds (r);
                }
            }
            auto stack = [this] (int width)
            {
                int y = metric::laneGap;
                for (auto* l : lanes)
                {
                    const auto h = l->arrange (width);
                    l->setBounds (0, y, width, h);
                    y += h;
                }
                return y;
            };
            auto width = std::max (metric::minWidth, viewport.getWidth());
            auto height = stack (width);
            if (height > viewport.getHeight() && viewport.getWidth() > metric::minWidth)
            {
                width = std::max (metric::minWidth, viewport.getWidth() - viewport.getScrollBarThickness());
                height = stack (width);
            }
            canvas.setSize (width, std::max (height, viewport.getMaximumVisibleHeight()));
            canvas.repaint();
            repaint();
        }

        void layoutDock (juce::Rectangle<int>& r)
        {
            dockArea = {};
            if (library)
            {
                masterDock.setSlim (true);
                dockArea = r.removeFromBottom (44);
                masterDock.setBounds (dockArea.reduced (metric::gutter, 0).withTrimmedRight (24).withTrimmedTop (9).withHeight (30));
                return;
            }
            const bool slim = r.getHeight() < 380;
            const auto w = r.getWidth() - 2 * metric::gutter;
            const bool hasReturn = projection.dockedReturn != noChannel;
            const auto side = std::max (150, w * 25 / 100), gap = w > 700 ? 44 : 16;
            const auto middle = std::max (120, w - (hasReturn ? side + gap : 0) - side - gap);
            const bool open = state.expandedByDefault && ! slim;
            auto h = slim ? 30 : 0;
            for (auto* d : { &returnDock, &masterDock, &outputsDock }) d->setSlim (slim);
            if (! slim)
                h = std::max ({ hasReturn ? returnDock.heightFor (side, open) : 0, masterDock.heightFor (middle, open), outputsDock.heightFor (side, open) });
            h = std::min (h, std::max (30, r.getHeight() / 2));
            dockArea = r.removeFromBottom (h + (slim ? 14 : 24));
            auto row = dockArea.reduced (metric::gutter, 0).withTrimmedTop (slim ? 9 : 16).withHeight (h);
            if (hasReturn) { returnDock.setBounds (row.removeFromLeft (side)); row.removeFromLeft (gap); }
            outputsDock.setBounds (row.removeFromRight (side));
            row.removeFromRight (gap);
            masterDock.setBounds (row);
        }

        void paintDock (juce::Graphics& g)
        {
            using namespace ui;
            if (dockArea.isEmpty()) return;
            g.setColour (colour::raised);
            g.fillRect (dockArea);
            g.setColour (colour::line);
            g.drawHorizontalLine (dockArea.getY(), 0.0f, static_cast<float> (getWidth()));
            const auto top = static_cast<float> (dockArea.getY());
            const auto right = static_cast<float> (viewport.getX() + std::min (viewport.getWidth(), canvas.getWidth()) - metric::gutter / 2);
            const auto m = masterDock.getBounds().toFloat();
            const auto o = outputsDock.getBounds().toFloat();
            const auto y = top + 6.0f;
            if (library)
            {
                cable (g, { { right, top }, { right, m.getCentreY() }, { m.getRight(), m.getCentreY() } }, railOut(), false, false);
                return;
            }
            cable (g, { { right, top }, { right, y }, { o.getCentreX(), y }, { o.getCentreX(), o.getY() } }, railOut(), false, false);
            if (projection.intoMaster > 0)
                cable (g, { { o.getX(), o.getCentreY() }, { m.getRight(), m.getCentreY() } }, railOut(), false, false);
            if (projection.dockedReturn != noChannel)
            {
                const auto r = returnDock.getBounds().toFloat();
                const auto x = metric::gutter / 2.0f;
                cable (g, { { x, top }, { x, y }, { r.getCentreX(), y }, { r.getCentreX(), r.getY() } }, railSend(), true, false);
                if (projection.returnCard.reachesMaster)
                    cable (g, { { r.getRight(), r.getCentreY() }, { m.getX(), m.getCentreY() } }, railOut(), false, false);
            }
        }

        Studio& studio;
        Editor edits;
        juce::uint32 lastScroll = 0;
        Projection projection;
        std::vector<Row> libraryData;
        LibraryStats stats;
        State state;
        juce::String status, ground;
        bool library = false, inRelayout = false;
        int selectedNow = noChannel, ticks = 0, projections = 0, layouts = 0;
        juce::Rectangle<int> columns, footer, dockArea;

        ui::Segmented content { { { "Current Song", ui::icons::mixer(), "The channels of the open song" },
                                  { "Routing Library", ui::icons::browser(), "How each factory role is routed. Reference only" } } };
        ui::IconButton compactButton { "Compact FX: show effect counts instead of every effect", ui::icons::steps() };
        ui::IconButton expandButton { "Show every effect in every lane", ui::icons::plus() };
        ui::IconButton collapseButton { "Show effect counts in every lane", ui::icons::minus() };
        ui::IconButton previousButton { "Previous lane", upArrow() };
        ui::IconButton nextButton { "Next lane", downArrow() };
        juce::TextEditor search;
        juce::ComboBox picker, outputs;

        /** Scrolling sideways moves the column titles, which this view paints. */
        struct Scroller final : juce::Viewport
        {
            explicit Scroller (LanesView& v) : owner (v) {}
            void visibleAreaChanged (const juce::Rectangle<int>&) override { owner.lastScroll = juce::Time::getMillisecondCounter(); if (! owner.columns.isEmpty()) owner.repaint (owner.columns); }
            LanesView& owner;
        };
        /** Carries the rails on down to the dock when the lanes do not fill the view. */
        struct Canvas final : juce::Component
        {
            explicit Canvas (LanesView& v) : owner (v) { setInterceptsMouseClicks (false, true); }
            void paint (juce::Graphics& g) override
            {
                if (owner.lanes.isEmpty()) return;
                const auto from = static_cast<float> (owner.lanes.getLast()->getBottom()), to = static_cast<float> (getHeight());
                if (to <= from) return;
                const auto left = metric::gutter / 2.0f, right = static_cast<float> (getWidth()) - metric::gutter / 2.0f;
                cable (g, { { right, from }, { right, to } }, railOut(), false, false, false);
                if (! owner.library && owner.projection.dockedReturn != noChannel)
                    cable (g, { { left, from }, { left, to } }, railSend(), true, false, false);
            }
            LanesView& owner;
        };
        Canvas canvas { *this };
        juce::OwnedArray<Lane> lanes;
        Scroller viewport { *this };
        DockCard returnDock { *this }, masterDock { *this }, outputsDock { *this };

        static juce::Path upArrow()   { juce::Path p; p.addTriangle (12.0f, 6.0f, 19.0f, 17.0f, 5.0f, 17.0f); return p; }
        static juce::Path downArrow() { juce::Path p; p.addTriangle (12.0f, 18.0f, 19.0f, 7.0f, 5.0f, 7.0f); return p; }
    };

    // Lane ---------------------------------------------------------------------------------

    inline Lane::Lane (LanesView& v) : owner (v)
    {
        setWantsKeyboardFocus (true);
        addChildComponent (fold);
        fold.onClick = [this] { owner.setExpanded (row.id, ! expanded); };
    }

    inline void Lane::show (const Row& r, bool open, bool leftRail, bool rightRail)
    {
        if (r == row && open == expanded && leftRail == railLeft && rightRail == railRight && getTitle().isNotEmpty())
            return;
        if (r.id != row.id) cursor = -1;
        row = r;
        expanded = open;
        railLeft = leftRail;
        railRight = rightRail;
        cursor = std::min (cursor, static_cast<int> (row.path.size() + row.sends.size() + row.docked.size()));
        setTitle (row.accessible);
        fold.setVisible (row.canExpand());
        fold.setToggleState (expanded, juce::dontSendNotification);
        fold.setTitle ((expanded ? "Hide the effects of " : "Show the effects of ") + row.number + " " + row.title);
        fold.setTooltip (fold.getTitle());
        repaint();
    }

    inline int Lane::arrange (int width)
    {
        using namespace metric;
        const auto cols = LanesView::columnsFor (width);
        const auto top = row.heading.isNotEmpty() ? headingHeight : 0;
        const auto& rc = cols.right;

        // Heights first, then both side columns are centred on the right-hand stack.
        const auto n = static_cast<int> (row.path.size());
        const auto pathWidth = n > 0 ? (rc.getWidth() - (n - 1) * chainGap) / n : 0;
        int pathHeight = 0, stack = 0;
        for (const auto& c : row.path) pathHeight = std::max (pathHeight, cardHeight (c, pathWidth, expanded));
        stack = pathHeight + (row.pathMore.isNotEmpty() ? line : 0);
        std::vector<int> sendHeights;
        for (const auto& c : row.sends)
        {
            sendHeights.push_back (cardHeight (c, rc.getWidth(), expanded));
            stack += cardGap + sendHeights.back();
        }
        const auto insertHeight = std::max (cardHeight (row.inserts, cols.inserts.getWidth(), expanded), target + 10);
        const auto soundsHeight = expanded && ! row.sounds.empty() ? flowHeight (row.sounds, cols.source.getWidth()) + 6 : 0;
        const auto sourceHeight = 40 + soundsHeight;
        const auto body = std::max ({ stack, insertHeight, sourceHeight });
        const auto docks = row.docked.empty() ? 0 : dockedRow;
        frame = { gutter, top, width - 2 * gutter, body + 2 * pad + docks };

        auto y = frame.getY() + pad;
        sourceBox = cols.source.withY (y + (body - sourceHeight) / 2).withHeight (40);
        soundsBox = cols.source.withY (sourceBox.getBottom() + 6).withHeight (std::max (0, soundsHeight - 6));
        insertBox = cols.inserts.withY (y + (body - insertHeight) / 2).withHeight (insertHeight);
        y += (body - stack) / 2;
        pathBoxes.clear();
        sendBoxes.clear();
        dockedBoxes.clear();
        for (int i = 0; i < n; ++i)
            pathBoxes.push_back ({ rc.getX() + i * (pathWidth + chainGap), y, pathWidth, pathHeight });
        y += pathHeight;
        moreBox = {};
        if (row.pathMore.isNotEmpty()) { moreBox = rc.withY (y).withHeight (line); y += line; }
        for (const auto h : sendHeights) { sendBoxes.push_back (rc.withY (y + cardGap).withHeight (h)); y += cardGap + h; }
        for (size_t i = 0; i < row.docked.size(); ++i)
        {
            const auto w = std::min (260, textWidth (ui::monoFont (ui::type::caption), row.docked[i].number + dot() + row.docked[i].level) + 18);
            dockedBoxes.push_back ({ frame.getX() + 30 + static_cast<int> (i) * (w + 8), frame.getBottom() - dockedRow - 3, w, dockedRow - 2 });
        }
        fold.setBounds (insertBox.getRight() - target - 3, insertBox.getY() + 3, target, target);
        repaint();
        return frame.getBottom() + laneGap;
    }

    inline void Lane::resized() {}

    inline std::vector<Lane::Spot> Lane::spots() const
    {
        std::vector<Spot> out { { &row.inserts, insertBox } };
        for (size_t i = 0; i < pathBoxes.size(); ++i)   out.push_back ({ &row.path[i], pathBoxes[i] });
        for (size_t i = 0; i < sendBoxes.size(); ++i)   out.push_back ({ &row.sends[i], sendBoxes[i] });
        for (size_t i = 0; i < dockedBoxes.size(); ++i) out.push_back ({ &row.docked[i], dockedBoxes[i] });
        return out;
    }

    inline int Lane::spotAt (juce::Point<int> p) const
    {
        const auto all = spots();
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].box.contains (p)) return static_cast<int> (i);
        return -1;
    }

    inline void Lane::setCursor (int spot)
    {
        const auto all = spots();
        cursor = juce::jlimit (0, static_cast<int> (all.size()) - 1, spot);
        const auto& s = all[static_cast<size_t> (cursor)];
        if (s.card->channel >= 0 && s.card->channel < devicePairBase) owner.selectChannel (s.card->channel);
        juce::AccessibilityHandler::postAnnouncement (s.card->full, juce::AccessibilityHandler::AnnouncementPriority::medium);
        repaint();
    }

    inline void Lane::paint (juce::Graphics& g)
    {
        using namespace ui;
        const auto w = static_cast<float> (getWidth()), h = static_cast<float> (getHeight());
        const auto chosen = owner.selectedChannel();
        const auto is = [&] (const Card& c) { return ! owner.isLibrary() && chosen != noChannel && c.channel == chosen; };
        const bool own = row.id == owner.selectedId();
        bool related = own;
        for (const auto* list : { &row.path, &row.sends, &row.docked })
            for (const auto& c : *list) related = related || is (c);

        if (row.heading.isNotEmpty())
        {
            g.setFont (font (type::label, Weight::semibold));
            g.setColour (legible (row.source || owner.isLibrary() ? *row.colour : colour::textDim, colour::panel));
            g.drawText (row.heading, juce::Rectangle<int> (frame.getX() + 2, 0, frame.getWidth(), metric::headingHeight), juce::Justification::centredLeft, true);
        }

        const auto ground = colour::panel.interpolatedWith (colour::raised, 0.8f);
        const auto f = frame.toFloat();
        g.setColour (ground);
        g.fillRoundedRectangle (f, size::radius + 2.0f);
        const bool focused = hasKeyboardFocus (false);
        g.setColour (focused || own ? colour::accent : related ? colour::accent.withAlpha (0.6f) : colour::line);
        g.drawRoundedRectangle (f.reduced (focused ? 1.0f : 0.5f), size::radius + 2.0f, focused ? 2.0f : 1.0f);

        const auto part = legible (*row.colour, ground, 3.0f);
        const auto send = LanesView::railSend(), out = LanesView::railOut();
        const auto dim = [&] (juce::Colour c) { return c.interpolatedWith (ground, 0.55f); };
        const auto railX = metric::gutter / 2.0f, outX = w - metric::gutter / 2.0f;
        if (railLeft)  cable (g, { { railX, 0.0f }, { railX, h } }, send, true, false, false);
        if (railRight) cable (g, { { outX, 0.0f }, { outX, h } }, out, false, false, false);

        // Source card
        g.setColour (colour::control);
        g.fillRoundedRectangle (sourceBox.toFloat(), size::radius);
        g.setColour (own ? colour::accent : colour::lineStrong);
        g.drawRoundedRectangle (sourceBox.toFloat().reduced (0.5f), size::radius, own ? 1.5f : 1.0f);
        {
            auto in = sourceBox.reduced (metric::pad, 4);
            const bool all = showsTools();
            if (all || (! owner.isLibrary() && (row.muted || row.solo)))   // a mute or solo that is on always shows
            {
                const struct { int tool; const char* text; bool on; juce::Colour colour; } tools[] { { 0, "M", row.muted, colour::mute }, { 1, "S", row.solo, colour::solo }, { 2, "...", false, colour::text } };
                for (const auto& t : tools)
                {
                    const auto b = toolBox (t.tool).toFloat().reduced (1.0f, 3.0f);
                    if (b.isEmpty() || ! (all || t.on)) continue;
                    in.setRight (std::min (in.getRight(), toolBox (t.tool).getX() - 2));
                    const auto fill = t.on ? colour::control.interpolatedWith (t.colour, 0.3f) : colour::controlHover;
                    g.setColour (fill);
                    g.fillRoundedRectangle (b, size::radiusSmall);
                    g.setColour (t.on ? t.colour : colour::lineStrong);
                    g.drawRoundedRectangle (b.reduced (0.5f), size::radiusSmall, 1.0f);
                    g.setColour (legible (t.on ? t.colour : colour::text, fill));
                    g.setFont (font (type::caption, Weight::semibold));
                    g.drawText (t.text, b, juce::Justification::centred, false);
                }
            }
            g.setFont (monoFont (type::caption));
            auto badge = in.removeFromLeft (std::max (24, textWidth (g.getCurrentFont(), row.number) + 8)).withSizeKeepingCentre (std::max (24, textWidth (g.getCurrentFont(), row.number) + 8), 20).toFloat();
            const auto fill = colour::control.interpolatedWith (part, 0.18f);
            g.setColour (fill);
            g.fillRoundedRectangle (badge, size::radiusSmall);
            g.setColour (part);
            g.drawRoundedRectangle (badge.reduced (0.5f), size::radiusSmall, 1.0f);
            g.setColour (legible (part, fill));
            g.drawText (row.number, badge, juce::Justification::centred, false);
            in.removeFromLeft (6);
            const auto iconId = row.iconId.toStdString();
            if (const auto icon = model::icons::find (iconId); icon.valid() && in.getWidth() > 110)
            {
                ui::drawInstrumentIcon (g, icon, in.removeFromLeft (20).withSizeKeepingCentre (18, 18).toFloat(), part);
                in.removeFromLeft (6);
            }
            g.setFont (font (type::label, Weight::semibold));
            g.setColour (colour::text);
            g.drawText (row.title, in.removeFromTop (17), juce::Justification::centredLeft, true);
            g.setFont (font (type::caption));
            g.setColour (legible (colour::textDim, colour::control));
            g.drawText (row.subtitle, in, juce::Justification::centredLeft, true);
        }
        if (! soundsBox.isEmpty())
            drawChips (g, row.sounds, soundsBox.getPosition(), soundsBox.getWidth(), ground);

        // Cables sit in the corridors between the columns, so they never pass under a card.
        const auto s = sourceBox.toFloat(), in = insertBox.toFloat();
        cable (g, { { s.getRight(), s.getCentreY() }, { in.getX(), s.getCentreY() } }, part, false, own);
        const auto outJack = in.getCentreY() - 6.0f, sendJack = in.getCentreY() + 6.0f;
        if (! pathBoxes.empty())
        {
            const auto t = pathBoxes.front().toFloat();
            const auto x = in.getRight() + 13.0f;
            cable (g, { { in.getRight(), outJack }, { x, outJack }, { x, t.getCentreY() }, { t.getX(), t.getCentreY() } },
                   row.path.front().inactive ? dim (part) : part, false, own || is (row.path.front()));
            for (size_t i = 1; i < pathBoxes.size(); ++i)
                cable (g, { { pathBoxes[i - 1].toFloat().getRight(), t.getCentreY() }, { pathBoxes[i].toFloat().getX(), t.getCentreY() } }, part, false, own || is (row.path[i]));
        }
        for (size_t i = 0; i < sendBoxes.size(); ++i)
        {
            const auto t = sendBoxes[i].toFloat();
            const auto x = in.getRight() + 25.0f;
            cable (g, { { in.getRight(), sendJack }, { x, sendJack }, { x, t.getCentreY() }, { t.getX(), t.getCentreY() } },
                   row.sends[i].inactive ? dim (send) : send, true, own || is (row.sends[i]));
        }
        if (! dockedBoxes.empty())
        {
            const auto y = dockedBoxes.front().toFloat().getCentreY();
            const auto x = in.getX() + 24.0f;
            const bool off = std::all_of (row.docked.begin(), row.docked.end(), [] (const Card& c) { return c.inactive; });
            cable (g, { { x, in.getBottom() }, { x, y }, { railX, y } }, off ? dim (send) : send, true, own || is (row.docked.front()));
        }

        // What reaches the master joins the right-hand rail. That line is a drawing aid, not a channel.
        std::vector<float> joins;
        if (! row.path.empty() && row.path.back().reachesMaster && ! row.path.front().inactive) joins.push_back (pathBoxes.back().toFloat().getCentreY());
        else if (! row.path.empty() && row.path.back().channel == 0) joins.push_back (pathBoxes.back().toFloat().getCentreY());
        for (size_t i = 0; i < sendBoxes.size(); ++i)
            if (row.sends[i].reachesMaster) joins.push_back (sendBoxes[i].toFloat().getCentreY());
        if (! joins.empty())
        {
            const auto edge = (sendBoxes.empty() ? pathBoxes.back() : sendBoxes.back()).toFloat().getRight();
            const auto x = edge + 9.0f;
            for (const auto y : joins) cable (g, { { edge, y }, { x, y } }, out, false, false, false);
            if (joins.size() > 1) cable (g, { { x, joins.front() }, { x, joins.back() } }, out, false, false, false);
            const auto y = joins.front();
            cable (g, { { x, y }, { outX, y } }, out, false, false);
            g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ outX, y }));
        }

        const auto all = spots();
        auto at = [&] (size_t i) { return static_cast<int> (i) == cursor && focused; };
        drawCard (g, insertBox, row.inserts, expanded, own, at (0), part, fold.isVisible() ? metric::target : 0);
        size_t k = 1;
        for (size_t i = 0; i < pathBoxes.size(); ++i, ++k) drawCard (g, pathBoxes[i], row.path[i], expanded, is (row.path[i]), at (k), {});
        for (size_t i = 0; i < sendBoxes.size(); ++i, ++k) drawCard (g, sendBoxes[i], row.sends[i], expanded, is (row.sends[i]), at (k), {});
        if (! moreBox.isEmpty())
        {
            g.setFont (font (type::caption));
            g.setColour (legible (colour::textDim, ground));
            g.drawText (row.pathMore, moreBox.withTrimmedLeft (metric::pad), juce::Justification::centredLeft, true);
        }
        for (size_t i = 0; i < dockedBoxes.size(); ++i, ++k)
        {
            const auto b = dockedBoxes[i].toFloat();
            const auto fill = colour::control.interpolatedWith (colour::warning, 0.14f);
            g.setColour (fill);
            g.fillRoundedRectangle (b, size::radiusSmall);
            g.setColour (is (row.docked[i]) || at (k) ? colour::accent : colour::warning.withAlpha (0.6f));
            g.drawRoundedRectangle (b.reduced (0.5f), size::radiusSmall, at (k) ? 2.0f : 1.0f);
            g.setFont (monoFont (type::caption));
            g.setColour (legible (row.docked[i].inactive ? colour::textDim : colour::warning, fill));
            g.drawText (row.docked[i].number + dot() + row.docked[i].level, b, juce::Justification::centred, true);
        }
        if (showsTools())   // the levels of this lane can be dragged
            for (size_t i = 0; i < sendBoxes.size(); ++i)
            {
                g.setColour (colour::warning.withAlpha (0.55f));
                g.drawRoundedRectangle (levelBox (row.sends[i], sendBoxes[i]).toFloat().reduced (0.5f, 2.5f), size::radiusSmall, 1.0f);
            }
    }

    inline bool Lane::showsTools() const { return ! owner.isLibrary() && (hovering || hasKeyboardFocus (true) || row.id == owner.selectedId()); }

    inline juce::Rectangle<int> Lane::toolBox (int tool) const
    {
        if (owner.isLibrary() || (sourceBox.getWidth() < 190 && tool < 2)) return {};
        return { sourceBox.getRight() - 4 - (3 - tool) * metric::target, sourceBox.getCentreY() - metric::target / 2, metric::target, metric::target };
    }

    inline juce::Rectangle<int> Lane::levelBoxOf (int spot) const
    {
        const auto first = 1 + static_cast<int> (pathBoxes.size()), pills = first + static_cast<int> (sendBoxes.size());
        if (owner.isLibrary() || spot < first || spot >= pills + static_cast<int> (dockedBoxes.size())) return {};
        return spot >= pills ? dockedBoxes[static_cast<size_t> (spot - pills)] : levelBox (row.sends[static_cast<size_t> (spot - first)], sendBoxes[static_cast<size_t> (spot - first)]);
    }

    inline int Lane::levelAt (juce::Point<int> p) const
    {
        const auto i = spotAt (p);
        return i > 0 && levelBoxOf (i).contains (p) ? i : -1;
    }

    /** The effect of this channel whose chip is at `p`. */
    inline model::Id Lane::effectAt (juce::Point<int> p) const
    {
        if (owner.isLibrary() || ! expanded || ! insertBox.contains (p)) return model::invalidId;
        const auto boxes = chipBoxes (row.inserts, insertBox);
        for (size_t i = 0; i < boxes.size(); ++i)
            if (boxes[i].expanded (metric::chipGap / 2).contains (p)) return owner.effectId (row.channel, static_cast<int> (i));
        return model::invalidId;
    }

    /** What a right-click offers. -1 is the channel's own card, 0 its inserts, then its outputs and sends. */
    inline juce::PopupMenu Lane::menuAt (int spot, juce::Point<int> pos)
    {
        if (owner.isLibrary() || row.channel < 0) return {};
        auto& e = owner.editor();
        const auto all = spots();
        const auto inView = [this] (juce::Rectangle<int> r) { return owner.getLocalArea (this, r); };
        if (spot < 0 || spot >= static_cast<int> (all.size())) return e.channelMenu (row.channel, inView (insertBox));
        if (spot == 0)
        {
            const auto fx = effectAt (pos);
            return fx != model::invalidId ? e.effectMenu (row.channel, fx) : e.effectsMenu (row.channel, inView (insertBox));
        }
        const auto& s = all[static_cast<size_t> (spot)];
        const auto paths = static_cast<int> (pathBoxes.size());
        if (spot == 1 || (spot <= paths && s.card->channel < 0))
            return e.outputMenu (row.channel, s.card->channel, inView (s.box));
        if (spot <= paths) return e.channelMenu (s.card->channel, inView (s.box));
        auto menu = e.sendMenu (row.channel, s.card->channel, inView (levelBoxOf (spot)));
        menu.addSeparator();
        e.addChannelSubMenu (menu, s.card->channel, inView (s.box));
        return menu;
    }

    inline void Lane::showMenuAt (int spot, juce::Rectangle<int> area, juce::Point<int> pos) { owner.showMenu (menuAt (spot, pos), localAreaToGlobal (area)); }

    inline void Lane::mouseDown (const juce::MouseEvent& e)
    {
        const auto i = spotAt (e.getPosition());
        if (! owner.isLibrary())
        {
            const auto here = juce::Rectangle<int> (1, 1).withPosition (e.getPosition());
            if (e.mods.isPopupMenu())
            {
                owner.select (row.id);
                showMenuAt (i, here, e.getPosition());
                return;
            }
            for (int t = 0; t < 3; ++t)
                if (toolBox (t).contains (e.getPosition()))
                {
                    owner.select (row.id);
                    if (t == 0)      owner.editor().toggleMute (row.channel);
                    else if (t == 1) owner.editor().toggleSolo (row.channel, e.mods.isCommandDown());
                    else             showMenuAt (-1, toolBox (t));
                    return;
                }
            if (const auto level = levelAt (e.getPosition()); level > 0)
            {
                owner.select (row.id);
                owner.editor().beginLevel (row.channel, spots()[static_cast<size_t> (level)].card->channel);
                return;
            }
        }
        const auto all = spots();
        const auto* card = i >= 0 ? all[static_cast<size_t> (i)].card : nullptr;
        if (card != nullptr && card->channel >= 0 && card->channel < devicePairBase) owner.selectChannel (card->channel);
        else owner.select (row.id);
    }

    inline void Lane::mouseDrag (const juce::MouseEvent& e)
    {
        if (owner.editor().isDragging() && std::abs (e.getDistanceFromDragStartY()) >= 3)
            owner.editor().dragLevel (-static_cast<float> (e.getDistanceFromDragStartY()) / 4.0f * (e.mods.isShiftDown() ? 0.1f : 0.5f));   // as in Matrix
    }

    inline void Lane::mouseUp (const juce::MouseEvent&) { owner.editor().endLevel(); }

    inline void Lane::mouseMove (const juce::MouseEvent& e)
    {
        setMouseCursor (levelAt (e.getPosition()) > 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
        if (! std::exchange (hovering, true)) repaint();
    }

    inline void Lane::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        const auto level = levelAt (e.getPosition());
        if (level > 0 && std::abs (w.deltaY) > 1.0e-5f && ! e.mods.isCommandDown() && owner.wheelMayEdit (row.id)
            && owner.editor().wheelLevel (row.channel, spots()[static_cast<size_t> (level)].card->channel, (w.deltaY > 0.0f ? 1.0f : -1.0f) * (e.mods.isShiftDown() ? 0.1f : 1.0f)))
            return;
        Component::mouseWheelMove (e, w);
    }

    inline void Lane::mouseDoubleClick (const juce::MouseEvent& e)
    {
        const auto i = spotAt (e.getPosition());
        if (! owner.isLibrary())
        {
            for (int t = 0; t < 3; ++t)
                if (toolBox (t).contains (e.getPosition())) return;
            if (const auto level = levelAt (e.getPosition()); level > 0)
            {
                owner.editor().typeLevel (row.channel, spots()[static_cast<size_t> (level)].card->channel, owner.getLocalArea (this, levelBoxOf (level)));
                return;
            }
            if (const auto fx = effectAt (e.getPosition()); fx != model::invalidId)
            {
                owner.editor().openEffect (row.channel, fx);
                return;
            }
        }
        if (i > 0) { const auto c = spots()[static_cast<size_t> (i)].card->channel; owner.goTo (c); }
        else if (row.canExpand()) owner.setExpanded (row.id, ! expanded);
    }

    inline bool Lane::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress (juce::KeyPress::escapeKey) && owner.editor().isDragging()) { owner.editor().cancelLevel(); return true; }
        if (key == juce::KeyPress (juce::KeyPress::F10Key, juce::ModifierKeys::shiftModifier, 0) && ! owner.isLibrary())
        {
            showMenuAt (cursor, cursor < 0 ? sourceBox : spots()[static_cast<size_t> (cursor)].box);
            return true;
        }
        if (key.getModifiers().isAnyModifierKeyDown()) return false;
        const auto is = [&] (int code) { return key.getKeyCode() == code; };
        if (is (juce::KeyPress::downKey))  { owner.step (1); return true; }
        if (is (juce::KeyPress::upKey))    { owner.step (-1); return true; }
        if (is (juce::KeyPress::rightKey)) { setCursor (cursor + 1); return true; }
        if (is (juce::KeyPress::leftKey))  { setCursor (cursor - 1); return true; }
        if (is (juce::KeyPress::returnKey))
        {
            if (cursor > 0)
            {
                const auto channel = spots()[static_cast<size_t> (cursor)].card->channel;
                owner.goTo (channel);
            }
            else if (row.canExpand()) owner.setExpanded (row.id, ! expanded);
            return true;
        }
        return false;
    }

    inline void Lane::focusGained (FocusChangeType cause)
    {
        if (cause == focusChangedByTabKey)
        {
            owner.select (row.id);
            owner.reveal (row.id);
        }
        repaint();
    }

    inline juce::String Lane::getTooltip()
    {
        const auto i = spotAt (getMouseXYRelative());
        if (! owner.isLibrary())
        {
            const char* const tools[] { "Mute", "Solo (Ctrl-click: only this one)", "Everything you can change on this channel" };
            for (int t = 0; t < 3; ++t)
                if (toolBox (t).contains (getMouseXYRelative())) return tools[t];
            if (i > 0 && levelAt (getMouseXYRelative()) > 0)
                return spots()[static_cast<size_t> (i)].card->full + "\nDrag up or down to change the level (Shift: fine). Double-click to type it. The wheel works on the selected lane.";
            if (i >= 0) return spots()[static_cast<size_t> (i)].card->full + ". Right-click to edit";
        }
        if (i >= 0) return spots()[static_cast<size_t> (i)].card->full;
        return sourceBox.contains (getMouseXYRelative()) ? row.inserts.full : juce::String();
    }

    inline std::unique_ptr<juce::AccessibilityHandler> Lane::createAccessibilityHandler()
    {
        juce::AccessibilityActions actions;
        actions.addAction (juce::AccessibilityActionType::press, [this] { owner.select (row.id); });
        actions.addAction (juce::AccessibilityActionType::showMenu, [this] { showMenuAt (cursor, sourceBox); });
        return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::listItem, std::move (actions));
    }

    // Dock ---------------------------------------------------------------------------------

    inline void DockCard::show (const Card& c, const juce::String& text, const juce::Colour& token)
    {
        card = c;
        caption = text;
        tintToken = &token;
        setTitle ((caption.isNotEmpty() ? caption + ". " : juce::String()) + card.full);
        repaint();
    }

    inline int DockCard::heightFor (int width, bool expanded) const
    {
        const auto inner = std::max (40, width - 2 * metric::pad);
        return 10 + (caption.isNotEmpty() ? metric::line : 0) + metric::titleLine + card.lines.size() * metric::line
             + (expanded && ! card.chips.empty() ? flowHeight (card.chips, inner) + 4 : metric::line);
    }

    inline void DockCard::paint (juce::Graphics& g)
    {
        using namespace ui;
        const auto tint = *tintToken;
        const auto r = getLocalBounds().toFloat();
        const auto fill = colour::control.interpolatedWith (tint, 0.12f);
        const bool on = card.channel != noChannel && owner.selectedChannel() == card.channel;
        const bool focus = hasKeyboardFocus (false);
        g.setColour (fill);
        g.fillRoundedRectangle (r, size::radius);
        g.setColour (on || focus ? colour::accent : tint.withAlpha (0.7f));
        g.drawRoundedRectangle (r.reduced (focus ? 1.0f : 0.5f), size::radius, focus ? 2.5f : on ? 2.0f : 1.0f);
        const auto bright = legible (tint, fill), dim = legible (colour::textDim, fill), text = legible (colour::text, fill);
        auto in = getLocalBounds().reduced (metric::pad, slim ? 2 : 5);
        if (slim)
        {
            g.setFont (font (type::label, Weight::semibold));
            g.setColour (text);
            g.drawText ((card.number.isNotEmpty() ? card.number + "  " : juce::String()) + card.title + dot() + card.summary, in, juce::Justification::centred, true);
            return;
        }
        if (caption.isNotEmpty())
        {
            g.setFont (font (type::caption, Weight::semibold));
            g.setColour (bright);
            g.drawText (caption, in.removeFromTop (metric::line), juce::Justification::centred, true);
        }
        g.setFont (font (type::label, Weight::semibold));
        g.setColour (text);
        g.drawText (card.title, in.removeFromTop (metric::titleLine), juce::Justification::centred, true);
        g.setFont (font (type::caption));
        g.setColour (dim);
        for (const auto& l : card.lines) g.drawText (l, in.removeFromTop (metric::line), juce::Justification::centred, true);
        if (owner.expandedByDefault() && ! card.chips.empty() && in.getHeight() >= metric::chip)
        {
            const auto boxes = flow (card.chips, in.getWidth());
            const auto used = boxes.size() == 1 || boxes.back().getY() == 0 ? boxes.back().getRight() : in.getWidth();
            drawChips (g, card.chips, { in.getX() + (in.getWidth() - used) / 2, in.getY() + 2 }, in.getWidth(), fill);
        }
        else
            g.drawText (card.summary, in.removeFromTop (metric::line), juce::Justification::centred, true);
    }

    inline void DockCard::mouseDown (const juce::MouseEvent& e)
    {
        if (card.channel >= 0) owner.selectChannel (card.channel);
        if (e.mods.isPopupMenu()) showMenu (juce::Rectangle<int> (1, 1).withPosition (e.getPosition()));
    }

    inline void DockCard::showMenu (juce::Rectangle<int> area)
    {
        if (! owner.isLibrary() && card.channel >= 0)
            owner.showMenu (owner.editor().channelMenu (card.channel, getBounds()), localAreaToGlobal (area));
    }

    inline bool DockCard::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress (juce::KeyPress::F10Key, juce::ModifierKeys::shiftModifier, 0)) { showMenu (getLocalBounds()); return true; }
        if (key == juce::KeyPress (juce::KeyPress::returnKey) && card.channel >= 0) { owner.selectChannel (card.channel); return true; }
        if (key == juce::KeyPress (juce::KeyPress::upKey)) { owner.step (-1); return true; }
        if (key == juce::KeyPress (juce::KeyPress::downKey)) { owner.step (1); return true; }
        return false;
    }

    inline std::unique_ptr<juce::AccessibilityHandler> DockCard::createAccessibilityHandler()
    {
        juce::AccessibilityActions actions;
        actions.addAction (juce::AccessibilityActionType::press, [this] { if (card.channel >= 0) owner.selectChannel (card.channel); });
        actions.addAction (juce::AccessibilityActionType::showMenu, [this] { showMenu (getLocalBounds()); });
        return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::button, std::move (actions));
    }
}
