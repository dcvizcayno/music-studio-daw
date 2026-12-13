#include "StageView.h"

#include "../StageTemplates.h"

#include <ms/model/Roles.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;
    namespace st = model::stage;

    namespace
    {
        constexpr float maxAngleRad = juce::MathConstants<float>::pi / 3.0f;   // hard left/right = 60 degrees off centre
        constexpr float frontRadius = 0.28f;                                   // depth 0, as a share of the stage radius
        constexpr float dotRadius = 13.0f;

        juce::String panText (float pan)
        {
            const auto amount = juce::roundToInt (std::abs (pan) * 100.0f);
            if (amount < 3)
                return "Centre";
            return juce::String (pan < 0.0f ? "Left " : "Right ") + juce::String (amount);
        }

        juce::String depthWord (float depth)
        {
            return depth < 0.2f ? "front" : depth < 0.45f ? "near" : depth < 0.7f ? "middle" : "back";
        }

        juce::String dbText (float gain)
        {
            const auto db = gain > 0.0f ? 20.0f * std::log10 (gain) : -120.0f;
            return (db >= 0.05f ? "+" : "") + juce::String (db, 1) + " dB";
        }
    }

    StageView::StageView (Studio& s) : studio (s)
    {
        placeAllButton.setTooltip ("Places every channel with a role where that role usually sits (kick, bass and lead vocal centre front; pads and effects wide and back)");
        placeAllButton.onClick = [this]
        {
            studio.checkpoint();
            const auto n = st::placeAll (studio.project());
            studio.changed();
            studio.setMessage (n == 0 ? juce::String ("No channel has a role yet: set one with the mixer strip menu > Role")
                                      : "Placed " + juce::String (n) + (n == 1 ? " channel" : " channels") + " by role (Ctrl+Z undoes it)");
        };
        suggestButton.setTooltip ("Moves the selected channel to where its role usually sits");
        suggestButton.onClick = [this]
        {
            const auto c = currentChannel ? currentChannel() : -1;
            if (const auto where = st::suggestion (studio.project(), c))
            {
                studio.checkpoint();
                (void) st::place (studio.project(), c, *where);
                studio.changed();
            }
        };
        resetButton.setTooltip ("Moves the selected channel to the front centre: no pan, no room, full highs");
        resetButton.onClick = [this]
        {
            const auto c = currentChannel ? currentChannel() : -1;
            if (c > 0)
            {
                studio.checkpoint();
                (void) st::place (studio.project(), c, { 0.0f, 0.0f });
                studio.changed();
            }
        };
        templatesButton.setTooltip ("Stage templates: use a saved layout in this song, save this one, duplicate or delete them");
        templatesButton.onClick = [this] { showTemplatesMenu(); };
        for (auto* b : { &placeAllButton, &suggestButton, &resetButton, &templatesButton })
            addAndMakeVisible (b);
        studio.addListener (this);
    }

    StageView::~StageView()
    {
        studio.removeListener (this);
    }

    juce::File StageView::templatesFolder() const { return studio.userLibraryFolder().getChildFile ("Stage templates"); }

    void StageView::applyTemplate (const st::Template& t)
    {
        auto before = studio.project();
        const auto n = st::applyTemplate (studio.project(), t);
        const auto name = juce::String::fromUTF8 (t.name.c_str());
        if (n == 0)
        {
            studio.setMessage ("The " + name + " template has no place for the roles in this song (set roles in the mixer strip menu > Role)");
            return;
        }
        studio.checkpointFrom (std::move (before));
        studio.changed();
        studio.setMessage ("Placed " + juce::String (n) + (n == 1 ? " channel" : " channels") + " from the " + name + " template (Ctrl+Z undoes it)");
    }

    void StageView::saveTemplateAs()
    {
        const auto layout = st::capture (studio.project(), {});
        if (layout.places.empty())
        {
            studio.setMessage ("Nothing to save yet: place channels that have a role on the stage first");
            return;
        }
        auto* w = new juce::AlertWindow ("Save Stage template", "Keeps each role's side and depth, for any song.", juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", stageTemplates::freeName (templatesFolder(), "My stage"));
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<StageView> (this), w, captured = layout] (int result)
        {
            auto layout = captured;
            if (safe == nullptr || result != 1)
                return;
            const auto name = w->getTextEditorContents ("name").trim();
            layout.name = name.toStdString();
            const auto existed = stageTemplates::fileFor (safe->templatesFolder(), name).existsAsFile();
            const auto saved = stageTemplates::save (safe->templatesFolder(), layout);
            safe->studio.setMessage (saved.failed() ? saved.getErrorMessage()
                                                    : (existed ? "Replaced the Stage template " : "Saved the Stage template ") + name
                                                      + " (" + juce::String (layout.places.size()) + " places)");
        }), true);
    }

    void StageView::showTemplatesMenu()
    {
        const auto folder = templatesFolder();
        const auto files = stageTemplates::list (folder);
        juce::PopupMenu use, copy, remove;
        use.addItem ("Default (each role's usual place)", [this] { applyTemplate (st::defaultTemplate()); });
        for (const auto& f : files)
        {
            const auto name = f.getFileNameWithoutExtension();
            use.addItem (name, [this, f]
            {
                st::Template t;
                if (stageTemplates::load (f, t))
                    applyTemplate (t);
                else
                    studio.setMessage ("Cannot read " + f.getFullPathName());
            });
            copy.addItem (name, [this, folder, f]
            {
                const auto made = stageTemplates::duplicate (folder, f);
                studio.setMessage (made.existsAsFile() ? "Made " + made.getFileNameWithoutExtension() : "Could not duplicate " + f.getFileNameWithoutExtension());
            });
            remove.addItem (name, [this, f]
            {
                const auto name = f.getFileNameWithoutExtension();
                juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Delete Stage template",
                    "Delete " + name + "? Songs are not changed; the file goes to the trash where the system has one.", "Delete", "Cancel", nullptr,
                    juce::ModalCallbackFunction::create ([this, f, name] (int ok)
                    {
                        if (ok == 1)
                            studio.setMessage ((f.moveToTrash() || f.deleteFile()) ? "Deleted the Stage template " + name : "Could not delete " + name);
                    }));
            });
        }
        juce::PopupMenu m;
        m.addSubMenu ("Use in this song", use);
        m.addItem ("Save this layout as a template...", [this] { saveTemplateAs(); });
        m.addSeparator();
        m.addSubMenu ("Duplicate", copy, ! files.isEmpty());
        m.addSubMenu ("Delete", remove, ! files.isEmpty());
        m.addItem ("Show the templates folder", [folder]
        {
            (void) folder.createDirectory();
            folder.revealToUser();
        });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&templatesButton));
    }

    void StageView::refreshButtons()
    {
        const auto c = currentChannel ? currentChannel() : -1;
        suggestButton.setEnabled (c > 0 && st::suggestion (studio.project(), c).has_value());
        resetButton.setEnabled (c > 0);
    }

    juce::Rectangle<float> StageView::stageArea() const
    {
        auto r = getLocalBounds().withTrimmedRight (sideWidth).reduced (space::lg, space::md).toFloat();
        // A half circle: as wide as it can be while its radius fits the height (with room for labels).
        const auto radius = std::min (r.getWidth() / 2.0f / std::sin (maxAngleRad) * 0.92f, r.getHeight() - 28.0f);
        return juce::Rectangle<float> (radius * 2.0f, radius).withCentre ({ r.getCentreX(), r.getY() + radius / 2.0f + 10.0f });
    }

    juce::Point<float> StageView::pointFor (st::Placement p) const
    {
        const auto area = stageArea();
        const auto radius = area.getHeight();
        const juce::Point<float> listener { area.getCentreX(), area.getBottom() };
        const auto theta = juce::jlimit (-1.0f, 1.0f, p.angle) * maxAngleRad;
        const auto r = radius * (frontRadius + (1.0f - frontRadius) * juce::jlimit (0.0f, 1.0f, p.depth));
        return listener + juce::Point<float> (std::sin (theta), -std::cos (theta)) * r;
    }

    st::Placement StageView::placementAt (juce::Point<float> pos) const
    {
        const auto area = stageArea();
        const auto radius = std::max (1.0f, area.getHeight());
        const juce::Point<float> listener { area.getCentreX(), area.getBottom() };
        const auto v = pos - listener;
        const auto theta = std::atan2 (v.x, -v.y);
        const auto r = std::sqrt (v.x * v.x + v.y * v.y) / radius;
        return { juce::jlimit (-1.0f, 1.0f, theta / maxAngleRad), juce::jlimit (0.0f, 1.0f, (r - frontRadius) / (1.0f - frontRadius)) };
    }

    int StageView::channelAt (juce::Point<float> pos) const
    {
        int best = -1;
        float bestDist = dotRadius + 4.0f;
        for (const auto c : st::stageChannels (studio.project()))
        {
            const auto d = pointFor (st::placementOf (studio.project(), c)).getDistanceFrom (pos);
            if (d < bestDist)
            {
                best = c;
                bestDist = d;
            }
        }
        return best;
    }

    juce::Colour StageView::channelColour (int channel) const
    {
        const auto& p = studio.project();
        for (const auto& t : p.tracks)
            if (t.mixerChannel == channel && t.kind != model::TrackKind::folder)
                return contentColour (t.colour);
        for (const auto& i : p.instruments)
            if (i.mixerChannel == channel)
                return contentColour (i.colour);
        return colour::accent;
    }

    void StageView::resized()
    {
        auto side = getLocalBounds().removeFromRight (sideWidth).reduced (space::md);
        auto bottom = side.removeFromBottom (size::controlHeight);
        placeAllButton.setBounds (bottom);
        side.removeFromBottom (space::sm);
        auto row = side.removeFromBottom (size::controlHeight);
        suggestButton.setBounds (row.removeFromLeft (row.getWidth() / 2 - space::xs / 2));
        row.removeFromLeft (space::xs);
        resetButton.setBounds (row);
        side.removeFromBottom (space::sm);
        templatesButton.setBounds (side.removeFromBottom (size::controlHeight));
        refreshButtons();
    }

    // ---------------------------------------------------------------------------------
    void StageView::mouseDown (const juce::MouseEvent& e)
    {
        dragging = channelAt (e.position);
        moved = false;
        if (dragging > 0)
        {
            dragStart = studio.project();
            if (onSelect)
                onSelect (dragging);
        }
    }

    void StageView::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragging <= 0 || e.getDistanceFromDragStart() < 3)
            return;
        // Each move starts from the song as it was when the drag began, so the level trim never
        // accumulates rounding, and the whole drag is one undo step.
        auto song = dragStart;
        if (! st::place (song, dragging, placementAt (e.position)))
            return;
        if (! moved)
        {
            studio.checkpoint();
            moved = true;
        }
        studio.project() = std::move (song);
        studio.changed();
    }

    void StageView::mouseUp (const juce::MouseEvent&)
    {
        dragging = -1;
    }

    void StageView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        const auto c = channelAt (e.position);
        if (const auto where = st::suggestion (studio.project(), c); c > 0 && where)
        {
            studio.checkpoint();
            (void) st::place (studio.project(), c, *where);
            studio.changed();
        }
    }

    void StageView::mouseMove (const juce::MouseEvent& e)
    {
        const auto c = channelAt (e.position);
        if (c != hover)
        {
            hover = c;
            setMouseCursor (c > 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    juce::String StageView::getTooltip()
    {
        const auto c = channelAt (getMouseXYRelative().toFloat());
        if (c <= 0)
            return {};
        const auto p = st::placementOf (studio.project(), c);
        return juce::String::fromUTF8 (studio.project().mixer[static_cast<size_t> (c)].name.c_str()) + ": " + panText (p.angle)
             + ", " + depthWord (p.depth) + ". Drag to move; double-click for its role's usual place.";
    }

    // ---------------------------------------------------------------------------------
    void StageView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        const auto& song = studio.project();
        const auto area = stageArea();
        const juce::Point<float> listener { area.getCentreX(), area.getBottom() };
        const auto radius = area.getHeight();

        // The stage: a wedge from hard left to hard right, rings for front, middle and back.
        {
            juce::Path wedge;
            wedge.startNewSubPath (listener);
            wedge.addCentredArc (listener.x, listener.y, radius, radius, 0.0f, -maxAngleRad, maxAngleRad, false);
            wedge.closeSubPath();
            g.setColour (colour::raised);
            g.fillPath (wedge);
            if (currentLook().glow)
            {
                juce::DropShadow (colour::accent.withAlpha (0.25f), 18, {}).drawForPath (g, wedge);
                g.setColour (colour::raised);
                g.fillPath (wedge);
            }
            g.setColour (colour::line);
            g.strokePath (wedge, juce::PathStrokeType (1.0f));

            g.setFont (font (type::caption));
            for (const auto [depth, label] : { std::pair { 0.0f, "Front" }, std::pair { 0.5f, "Middle" }, std::pair { 1.0f, "Back" } })
            {
                const auto r = radius * (frontRadius + (1.0f - frontRadius) * depth);
                juce::Path ring;
                ring.addCentredArc (listener.x, listener.y, r, r, 0.0f, -maxAngleRad, maxAngleRad, true);
                g.setColour (depth < 1.0f ? colour::hairline : colour::line);
                const float dashes[] { 3.0f, 4.0f };
                juce::PathStrokeType (1.0f).createDashedStroke (ring, ring, dashes, 2);
                g.fillPath (ring);
                const auto at = listener + juce::Point<float> (std::sin (maxAngleRad), -std::cos (maxAngleRad)) * r;
                g.setColour (colour::textFaint);
                g.drawText (label, juce::Rectangle<float> (60.0f, 14.0f).withCentre (at).translated (34.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft);
            }
            g.setColour (colour::hairline);
            g.drawLine (juce::Line<float> (listener, listener.translated (0.0f, -radius)), 1.0f);
            g.setColour (colour::textFaint);
            g.drawText ("Left", juce::Rectangle<float> (40.0f, 14.0f).withCentre (pointFor ({ -1.0f, 1.0f })).translated (-6.0f, -12.0f).toNearestInt(), juce::Justification::centred);
            g.drawText ("Right", juce::Rectangle<float> (40.0f, 14.0f).withCentre (pointFor ({ 1.0f, 1.0f })).translated (6.0f, -12.0f).toNearestInt(), juce::Justification::centred);
            g.drawText ("Centre", juce::Rectangle<float> (60.0f, 14.0f).withCentre (pointFor ({ 0.0f, 1.0f })).translated (0.0f, -10.0f).toNearestInt(), juce::Justification::centred);
            // The listener.
            drawIcon (g, icons::listen(), juce::Rectangle<float> (18.0f, 18.0f).withCentre (listener.translated (0.0f, -6.0f)), colour::textDim, false);
        }

        // Channels that crowd each other: a warning line between them.
        for (const auto& crowd : st::crowded (song))
        {
            g.setColour (colour::warning);
            const float dashes[] { 3.0f, 3.0f };
            g.drawDashedLine (juce::Line<float> (pointFor (st::placementOf (song, crowd.a)), pointFor (st::placementOf (song, crowd.b))), dashes, 2, 1.5f);
        }

        // Dots, back to front so the nearer ones sit on top.
        auto list = st::stageChannels (song);
        std::sort (list.begin(), list.end(), [&song] (int a, int b) { return st::placementOf (song, a).depth > st::placementOf (song, b).depth; });
        const auto current = currentChannel ? currentChannel() : -1;
        for (const auto c : list)
        {
            const auto placed = st::isPlaced (song, c);
            const auto centre = pointFor (st::placementOf (song, c));
            const auto dot = juce::Rectangle<float> (dotRadius * 2.0f, dotRadius * 2.0f).withCentre (centre);
            const auto col = channelColour (c);
            if (placed)
            {
                g.setColour (col);
                g.fillEllipse (dot);
            }
            else
            {
                g.setColour (colour::panel);
                g.fillEllipse (dot);
                g.setColour (col);
                g.drawEllipse (dot.reduced (1.0f), 2.0f);
            }
            if (c == current || c == hover)
            {
                g.setColour (c == current ? colour::accent : colour::lineStrong);
                g.drawEllipse (dot.expanded (3.0f), 2.0f);
            }
        }

        // Names in a second pass, so a dot never covers a name. The selected and hovered names go first, then
        // nearer parts; a name that would overlap another name or a dot is left out (its tooltip still names it).
        std::vector<int> order (list.rbegin(), list.rend());
        std::stable_partition (order.begin(), order.end(), [current, this] (int c) { return c == current || c == hover; });
        std::vector<juce::Rectangle<float>> taken;
        const auto nameFont = font (type::caption, Weight::medium);
        for (const auto c : order)
        {
            const auto centre = pointFor (st::placementOf (song, c));
            const auto name = juce::String::fromUTF8 (song.mixer[static_cast<size_t> (c)].name.c_str());
            const auto tw = std::min (92.0f, static_cast<float> (juce::GlyphArrangement::getStringWidthInt (nameFont, name)) + 8.0f);
            const auto pill = juce::Rectangle<float> (tw, 15.0f).withCentre (centre.translated (0.0f, dotRadius + 10.0f));
            const auto important = c == current || c == hover;
            auto clashes = std::any_of (taken.begin(), taken.end(), [&pill] (const auto& r) { return r.intersects (pill); });
            for (const auto other : list)
                if (other != c && ! clashes)
                    clashes = juce::Rectangle<float> (dotRadius * 2.0f, dotRadius * 2.0f).withCentre (pointFor (st::placementOf (song, other))).intersects (pill.reduced (2.0f));
            if (clashes && ! important)
                continue;
            taken.push_back (pill);
            g.setColour (colour::panel.withAlpha (0.85f));
            g.fillRoundedRectangle (pill, 3.0f);
            g.setFont (nameFont);
            g.setColour (st::isPlaced (song, c) ? colour::text : colour::textDim);
            g.drawText (name, pill.toNearestInt(), juce::Justification::centred, true);
        }
        if (list.empty())
        {
            g.setColour (colour::textFaint);
            g.setFont (font (type::label));
            g.drawText ("Nothing plays through a mixer channel yet. Give tracks their own channels to place them.",
                        area.toNearestInt(), juce::Justification::centred, true);
        }

        // The side column.
        g.setColour (colour::hairline);
        g.fillRect (getWidth() - sideWidth, 0, 1, getHeight());
        paintSide (g, getLocalBounds().removeFromRight (sideWidth).reduced (space::md));
    }

    void StageView::paintSide (juce::Graphics& g, juce::Rectangle<int> r)
    {
        const auto& song = studio.project();
        const auto c = currentChannel ? currentChannel() : -1;
        r.removeFromBottom (size::controlHeight * 3 + space::sm * 3);

        auto line = [&g, &r] (const juce::String& label, const juce::String& value)
        {
            auto row = r.removeFromTop (20);
            g.setFont (font (type::caption));
            g.setColour (colour::textDim);
            g.drawText (label, row, juce::Justification::centredLeft);
            g.setColour (colour::text);
            g.setFont (monoFont (type::caption));
            g.drawText (value, row, juce::Justification::centredRight);
        };

        if (c > 0 && c < static_cast<int> (song.mixer.size()))
        {
            const auto& m = song.mixer[static_cast<size_t> (c)];
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText (juce::String::fromUTF8 (m.name.c_str()), r.removeFromTop (22), juce::Justification::centredLeft, true);
            const auto role = model::roles::channelRole (song, c);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawText (role.role == model::roles::Role::none ? juce::String ("No role yet (mixer strip menu > Role)")
                                                              : juce::String (model::roles::info (role.role).name) + (role.guessed ? " (guessed)" : ""),
                        r.removeFromTop (16), juce::Justification::centredLeft, true);
            r.removeFromTop (space::sm);
            const auto placed = st::isPlaced (song, c);
            const auto p = st::placementOf (song, c);
            line ("Side", panText (p.angle));
            line ("Depth", placed ? depthWord (p.depth) + " (" + juce::String (juce::roundToInt (p.depth * 100.0f)) + "%)" : juce::String ("not placed"));
            line ("Fader", dbText (m.volume));
            const auto room = st::roomBus (song);
            float send = 0.0f;
            for (const auto& s : m.sends)
                if (s.target == room)
                    send = s.level;
            line ("Room send", room > 0 && send > 0.0f ? dbText (send) : juce::String ("none"));
            line ("High shelf", juce::String (m.eq.highGain, 1) + " dB");
        }
        else
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            g.drawFittedText ("Select a channel: click its dot.", r.removeFromTop (40), juce::Justification::topLeft, 2);
        }

        r.removeFromTop (space::md);
        const auto crowds = st::crowded (song);
        g.setFont (font (type::caption, Weight::semibold));
        g.setColour (colour::textFaint);
        g.drawText (crowds.empty() ? "HOW IT WORKS" : "CROWDED", r.removeFromTop (16), juce::Justification::centredLeft);
        g.setFont (font (type::caption));
        g.setColour (colour::textDim);
        juce::String text;
        if (crowds.empty())
            text = "Left and right is the pan. Further back is quieter, sends more to the Room bus and loses a little top end. Hollow dots are not placed yet.";
        else
        {
            // At most three pairs; the dashed lines on the stage show the rest.
            const auto shown = std::min<size_t> (3, crowds.size());
            for (size_t i = 0; i < shown; ++i)
                text << juce::String::fromUTF8 (song.mixer[static_cast<size_t> (crowds[i].a)].name.c_str()) << " and "
                     << juce::String::fromUTF8 (song.mixer[static_cast<size_t> (crowds[i].b)].name.c_str()) << " share a spot.\n";
            if (crowds.size() > shown)
                text << "And " << juce::String (static_cast<int> (crowds.size() - shown)) << " more (dashed lines).\n";
            text << "Move one of each pair to the other side or further back.";
        }
        g.saveState();
        g.reduceClipRegion (r);
        g.drawFittedText (text, r, juce::Justification::topLeft, std::max (1, r.getHeight() / 14), 0.9f);
        g.restoreState();
    }
}
