#include "RoutingView.h"
#include "../ui/InstrumentIcons.h"
#include "FloatingStrip.h"

#include <ms/dsp/Effects.h>
#include <ms/model/Routing.h>

#include <algorithm>
#include <map>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int deviceNode = 1000;               ///< node id of device output pair k = deviceNode + k
        constexpr float maxSendGain = model::Send::maxLevel;
        constexpr float nodeWidth = 168.0f, nodeHeight = 62.0f;
        constexpr float columnGap = 232.0f, rowGap = 86.0f, margin = 40.0f;

        bool isDevice (int node) noexcept { return node >= deviceNode; }
        int pairOf (int node) noexcept { return node - deviceNode; }

        juce::String channelName (const model::Project& p, int c)
        {
            if (c == 0)
                return "Master";
            if (isDevice (c))
                return "Out " + juce::String (pairOf (c) * 2 - 1) + "/" + juce::String (pairOf (c) * 2);
            if (c < 0 || c >= static_cast<int> (p.mixer.size()))
                return {};
            const auto n = juce::String::fromUTF8 (p.mixer[static_cast<size_t> (c)].name.c_str());
            return n.isNotEmpty() ? n : "Channel " + juce::String (c);
        }

        juce::String sendText (const model::Send& s)
        {
            juce::String t;
            if (s.preFader) t << "pre ";
            if (s.inverted) t << juce::String::fromUTF8 ("\xc3\xb8 ");   // "ø": polarity flipped
            t << gainToDbText (s.level);
            return t;
        }

        float stepDb (float gain, float db)
        {
            const auto now = gain <= 0.00001f ? -60.0f : juce::Decibels::gainToDecibels (gain);
            const auto next = now + db;
            return next <= -60.0f ? 0.0f : std::min (maxSendGain, juce::Decibels::decibelsToGain (next));
        }

        /** Runs a routing edit on the song. One undo step when it succeeds; the message
            when it is refused. */
        bool apply (Studio& studio, const std::function<bool (model::Project&)>& edit, const juce::String& refused = {})
        {
            auto before = studio.project();
            if (! edit (studio.project()))
            {
                studio.project() = std::move (before);   // routing edits change nothing when refused, but be sure
                if (refused.isNotEmpty())
                    studio.setMessage (refused);
                return false;
            }
            studio.checkpointFrom (std::move (before));
            studio.changed();
            return true;
        }

        /** Device output pairs to show: 2..4 when the device has them, and any pair in use. */
        std::vector<int> devicePairs (Studio& studio)
        {
            std::vector<int> pairs;
            const auto available = studio.player().deviceOutputPairs();
            for (int k = 2; k <= std::min (4, available); ++k)
                pairs.push_back (k);
            for (const auto& m : studio.project().mixer)
                if (m.directOut > 0 && std::find (pairs.begin(), pairs.end(), m.directOut) == pairs.end())
                    pairs.push_back (m.directOut);
            std::sort (pairs.begin(), pairs.end());
            return pairs;
        }

        /** Why a channel cannot output to (or send to) a node, or empty when it can. */
        juce::String refusal (const model::Project& p, int from, int to, bool send)
        {
            if (from == to)
                return "A channel cannot feed itself";
            if (send)
            {
                if (to == 0 || isDevice (to))
                    return "Sends go to a bus, not to an output";
                const auto& m = p.mixer[static_cast<size_t> (from)];
                for (const auto& s : m.sends)
                    if (s.target == to)
                        return "Already sent there";
                if (m.sends.size() >= static_cast<size_t> (model::MixerChannel::maxSends))
                    return "This channel has all 4 sends in use";
                return model::routing::canSendTo (p, from, to) ? juce::String() : juce::String ("That would make a loop");
            }
            if (isDevice (to))
                return {};
            return model::routing::canOutputTo (p, from, to) ? juce::String() : juce::String ("That would make a loop");
        }

        /** Effects on a channel that can be keyed: built-in compressors and gates, and loaded plugin
            effects with a sidechain input (audit H6). */
        std::vector<const model::Effect*> keyableEffects (Studio& studio, int channel)
        {
            const auto& p = studio.project();
            std::vector<const model::Effect*> out;
            if (channel <= 0 || channel >= static_cast<int> (p.mixer.size()))
                return out;
            for (const auto& e : p.mixer[static_cast<size_t> (channel)].effects)
            {
                if (e.isPlugin())
                {
                    if (const auto* plugin = studio.player().effectPlugin (e.id); plugin != nullptr && plugin->info().hasSidechainInput)
                        out.push_back (&e);
                }
                else if (const auto t = dsp::effectTypeFromString (e.type); t && dsp::supportsSidechain (*t))
                    out.push_back (&e);
            }
            return out;
        }

        juce::String effectName (const model::Effect& e)
        {
            if (e.isPlugin())
                return juce::File (juce::String::fromUTF8 (e.pluginPath.c_str())).getFileNameWithoutExtension();
            if (const auto t = dsp::effectTypeFromString (e.type))
                return dsp::displayName (*t);
            return juce::String::fromUTF8 (e.type.c_str());
        }

        /** Pre-fader, level steps, mute, invert and remove for one send. */
        juce::PopupMenu sendMenu (Studio& studio, int channel, int index)
        {
            juce::PopupMenu menu;
            const auto& mixer = studio.project().mixer;
            if (channel <= 0 || channel >= static_cast<int> (mixer.size()) || index >= static_cast<int> (mixer[static_cast<size_t> (channel)].sends.size()))
                return menu;
            const auto sd = mixer[static_cast<size_t> (channel)].sends[static_cast<size_t> (index)];
            auto set = [&studio, channel, index] (std::function<void (model::Send&)> f)
            {
                return [&studio, channel, index, f]
                {
                    apply (studio, [=] (model::Project& p)
                    {
                        auto& sends = p.mixer[static_cast<size_t> (channel)].sends;
                        if (index >= static_cast<int> (sends.size())) return false;
                        f (sends[static_cast<size_t> (index)]);
                        return true;
                    });
                };
            };
            menu.addSectionHeader (channelName (studio.project(), channel) + juce::String::fromUTF8 (" \xe2\x86\x92 ") + channelName (studio.project(), sd.target));
            menu.addItem ("Pre-fader", true, sd.preFader, set ([] (model::Send& s) { s.preFader = ! s.preFader; }));
            menu.addItem ("Level 0 dB", set ([] (model::Send& s) { s.level = 1.0f; }));
            menu.addItem ("Level -6 dB", set ([] (model::Send& s) { s.level = juce::Decibels::decibelsToGain (-6.0f); }));
            menu.addItem ("Level -12 dB", set ([] (model::Send& s) { s.level = juce::Decibels::decibelsToGain (-12.0f); }));
            menu.addItem ("Level max (+6 dB)", set ([] (model::Send& s) { s.level = maxSendGain; }));
            menu.addSeparator();
            menu.addItem ("Mute send", true, sd.muted, set ([] (model::Send& s) { s.muted = ! s.muted; }));
            menu.addItem ("Invert polarity", true, sd.inverted, set ([] (model::Send& s) { s.inverted = ! s.inverted; }));
            menu.addSeparator();
            menu.addItem ("Remove send", [&studio, channel, index]
            {
                apply (studio, [=] (model::Project& p)
                {
                    auto& sends = p.mixer[static_cast<size_t> (channel)].sends;
                    if (index >= static_cast<int> (sends.size())) return false;
                    sends.erase (sends.begin() + index);
                    p.pruneAutomation();
                    return true;
                });
            });
            return menu;
        }

        /** "New bus" and "New effects bus" items. `then` gets the new channel. */
        void addNewBusItems (juce::PopupMenu& menu, Studio& studio, std::function<bool (model::Project&, int bus)> then,
                             juce::Point<float> worldPos = { -1.0f, -1.0f })
        {
            auto make = [&studio, then, worldPos] (std::string type, std::string label)
            {
                return [&studio, then, worldPos, type, label]
                {
                    if (static_cast<int> (studio.project().mixer.size()) >= model::Project::maxMixerChannels)
                    {
                        studio.setMessage ("This version has " + juce::String (model::Project::maxMixerChannels - 1) + " mixer channels plus the master.");
                        return;
                    }
                    apply (studio, [=] (model::Project& p)
                    {
                        const auto bus = type.empty() ? model::routing::addBus (p) : makeEffectsBus (p, type, label);
                        if (bus < 0)
                            return false;
                        if (worldPos.x >= 0.0f)
                        {
                            p.mixer[static_cast<size_t> (bus)].graphX = worldPos.x;
                            p.mixer[static_cast<size_t> (bus)].graphY = worldPos.y;
                        }
                        return then == nullptr || then (p, bus);
                    }, "That route would make a loop");
                };
            };
            menu.addItem ("New bus", make ({}, {}));
            juce::PopupMenu fx;
            addEffectsBusItems (fx, &studio.pluginCatalog(),
                                [make] (std::string type, std::string label) { make (type, label)(); },
                                [&studio, make] (juce::String path, juce::String name)
                                {
                                    // A plain bus first (routed like any new bus), then the plugin in it.
                                    const auto before = studio.project().mixer.size();
                                    make ({}, {})();
                                    if (studio.project().mixer.size() <= before)
                                        return;
                                    const auto bus = static_cast<int> (studio.project().mixer.size()) - 1;
                                    studio.project().mixer[static_cast<size_t> (bus)].name = (name + " bus").toStdString();
                                    studio.setMessage (studio.addPluginEffect (bus, path).message);
                                }, &studio.pluginPolicy());
            menu.addSubMenu ("New effects bus", fx);
        }

        /** A text box laid over a send level to type a dB value. */
        class LevelTyper
        {
        public:
            explicit LevelTyper (juce::Component& parent)
            {
                box.setJustification (juce::Justification::centred);
                box.setFont (monoFont (type::label));
                box.setInputRestrictions (8, "-+0123456789.,");
                box.onReturnKey = [this] { commit(); };
                box.onEscapeKey = [this] { box.setVisible (false); };
                box.onFocusLost = [this] { box.setVisible (false); };
                parent.addChildComponent (box);
            }

            void open (juce::Rectangle<int> where, float gain, std::function<void (float)> done)
            {
                onDone = std::move (done);
                box.setBounds (where.withSizeKeepingCentre (std::max (where.getWidth(), 64), std::max (where.getHeight(), 22)));
                box.setText (gain <= 0.00001f ? juce::String ("-60") : juce::String (juce::Decibels::gainToDecibels (gain), 1), false);
                box.setVisible (true);
                box.grabKeyboardFocus();
                box.selectAll();
            }

        private:
            void commit()
            {
                const auto db = box.getText().replaceCharacter (',', '.').getFloatValue();
                box.setVisible (false);
                if (onDone)
                    onDone (db <= -60.0f ? 0.0f : std::min (maxSendGain, juce::Decibels::decibelsToGain (db)));
            }

            juce::TextEditor box;
            std::function<void (float)> onDone;
        };

        void setSendLevel (Studio& studio, int channel, int index, float gain)
        {
            apply (studio, [=] (model::Project& p)
            {
                auto& sends = p.mixer[static_cast<size_t> (channel)].sends;
                if (index >= static_cast<int> (sends.size())) return false;
                sends[static_cast<size_t> (index)].level = gain;
                return true;
            });
        }

        float meterPosition (float gain)
        {
            if (gain <= 0.00001f)
                return 0.0f;
            return juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (gain) + 60.0f) / 66.0f);
        }

        juce::Colour meterColour (float gain)
        {
            const auto db = gain <= 0.00001f ? -100.0f : juce::Decibels::gainToDecibels (gain);
            return db > -0.5f ? colour::meterHigh : db > -6.0f ? colour::meterMid : colour::meterLow;
        }
    }

    // =================================================================================
    class RoutingView::Graph final : public juce::Component, public juce::TooltipClient
    {
    public:
        explicit Graph (RoutingView& o) : owner (o), studio (o.studio), typer (*this)
        {
            setWantsKeyboardFocus (true);
        }

        void refresh()
        {
            layoutNodes();
            repaint();
        }

        void fit()
        {
            layoutNodes();
            if (nodes.empty() || getWidth() <= 0)
                return;
            auto box = nodes.front().world;
            for (const auto& n : nodes)
                box = box.getUnion (n.world);
            box = box.expanded (margin * 0.75f);
            zoom = juce::jlimit (0.45f, 1.25f, std::min (static_cast<float> (getWidth()) / box.getWidth(),
                                                          static_cast<float> (getHeight()) / box.getHeight()));
            pan = { (static_cast<float> (getWidth()) - box.getWidth() * zoom) * 0.5f - box.getX() * zoom,
                    (static_cast<float> (getHeight()) - box.getHeight() * zoom) * 0.5f - box.getY() * zoom };
            repaint();
        }

        void updateMeters()
        {
            const auto n = static_cast<int> (studio.project().mixer.size());
            levels.resize (static_cast<size_t> (n), 0.0f);
            bool moved = false;
            for (int c = 0; c < n; ++c)
            {
                const auto r = studio.player().takeChannelPeak (c);
                const auto now = std::max (r.left, r.right);
                auto& held = levels[static_cast<size_t> (c)];
                const auto next = std::max (now, held * 0.85f);
                moved = moved || std::abs (next - held) > 0.002f;
                held = next < 0.0005f ? 0.0f : next;
            }
            if (moved)
                repaint();
        }

        void resized() override
        {
            if (! fitted && getWidth() > 0)
            {
                fitted = true;
                fit();
            }
        }

        // ------------------------------------------------------------------ painting
        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::canvas);
            paintGrid (g);
            buildCables();

            const auto& song = studio.project();
            const auto graph = song.mixGraph();

            for (size_t i = 0; i < cables.size(); ++i)
                paintCable (g, cables[i], static_cast<int> (i) == selectedCable || static_cast<int> (i) == hoverCable);

            for (const auto& n : nodes)
                paintNode (g, n, graph);

            for (size_t i = 0; i < cables.size(); ++i)
                if (cables[i].kind == CableKind::send)
                    paintSendLabel (g, cables[i], static_cast<int> (i) == hoverLabel);

            if (mode == Mode::patch || mode == Mode::replug)
                paintPatchPreview (g);
            if (mode == Mode::box)
            {
                g.setColour (colour::accentSoft);
                g.fillRect (boxRect());
                g.setColour (colour::accent);
                g.drawRect (boxRect(), 1.0f);
            }
            if (song.mixer.size() <= 1)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::body));
                g.drawText ("No mixer channels yet. Right-click to add a bus.", getLocalBounds(), juce::Justification::centred);
            }
        }

        juce::String getTooltip() override
        {
            const auto pos = getMouseXYRelative().toFloat();
            if (const auto jack = jackAt (pos); jack.node >= 0)
            {
                const auto name = channelName (studio.project(), jack.node);
                switch (jack.kind)
                {
                    case JackKind::out:  return "Drag to a node to choose where " + name + " goes (drop on empty space for a new bus)";
                    case JackKind::send: return "Drag to a bus to add a send from " + name;
                    case JackKind::key:  return "Drag to the channel that should drive " + name + "'s compressor, gate or plugin (sidechain)";
                    case JackKind::in:   return "Input of " + name;
                }
            }
            if (const auto l = labelAt (pos); l >= 0)
                return "Send level: scroll or drag up and down to change, double-click to type, right-click for more";
            if (const auto c = cableAt (pos); c >= 0)
                return "Drag to re-plug, right-click for options, Delete to unplug";
            if (const auto n = nodeAt (pos); n >= 0 && ! isDevice (n))
                return n == 0 ? "The master. Right-click for options." : "Drag to move. Right-click for routing options; double-click to rename.";
            return {};
        }

        // ------------------------------------------------------------------ mouse
        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto pos = e.position;
            const auto jack = jackAt (pos);
            const bool onJack = jack.node >= 0 && jack.kind != JackKind::in;   // jacks win over labels and cables
            const auto label = onJack ? -1 : labelAt (pos);
            const auto cable = onJack || label >= 0 ? -1 : cableAt (pos);
            if (label != hoverLabel || cable != hoverCable)
            {
                hoverLabel = label;
                hoverCable = cable;
                repaint();
            }
            setMouseCursor (onJack                                       ? juce::MouseCursor::CrosshairCursor
                            : label >= 0                                 ? juce::MouseCursor::UpDownResizeCursor
                            : cable >= 0                                 ? juce::MouseCursor::PointingHandCursor
                                                                         : juce::MouseCursor::NormalCursor);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hoverLabel = hoverCable = -1;
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            const auto pos = e.position;
            downPos = pos;
            mode = Mode::none;
            dragged = false;

            if (e.mods.isMiddleButtonDown() || (e.mods.isAltDown() && ! e.mods.isPopupMenu()))
            {
                mode = Mode::pan;
                panStart = pan;
                return;
            }

            if (e.mods.isPopupMenu())
            {
                if (const auto l = labelAt (pos); l >= 0)
                    showMenu (sendMenu (studio, cables[static_cast<size_t> (l)].from, cables[static_cast<size_t> (l)].sendIndex));
                else if (const auto c = cableAt (pos); c >= 0)
                    showCableMenu (c);
                else if (const auto n = nodeAt (pos); n >= 0)
                {
                    if (std::find (selection.begin(), selection.end(), n) == selection.end())
                        selection = { n };
                    repaint();
                    showNodeMenu (n);
                }
                else
                    showCanvasMenu (pos);
                return;
            }

            if (const auto jack = jackAt (pos); jack.node >= 0 && jack.kind != JackKind::in)
            {
                mode = Mode::patch;
                patchFrom = jack.node;
                patchKind = jack.kind == JackKind::out ? CableKind::output : jack.kind == JackKind::send ? CableKind::send : CableKind::key;
                activeCable = -1;
                patchStart = jackPoint (jack.node, jack.kind);
                return;
            }

            if (const auto l = labelAt (pos); l >= 0)
            {
                mode = Mode::level;
                activeCable = l;
                levelBefore = studio.project();
                const auto& cb = cables[static_cast<size_t> (l)];
                levelStart = studio.project().mixer[static_cast<size_t> (cb.from)].sends[static_cast<size_t> (cb.sendIndex)].level;
                return;
            }

            if (const auto c = cableAt (pos); c >= 0)
            {
                selectedCable = c;
                selection.clear();
                mode = Mode::cablePending;
                activeCable = c;
                repaint();
                return;
            }
            selectedCable = -1;

            if (const auto n = nodeAt (pos); n >= 0)
            {
                const bool toggle = e.mods.isShiftDown() || e.mods.isCommandDown();
                const bool inSelection = std::find (selection.begin(), selection.end(), n) != selection.end();
                if (toggle)
                {
                    if (inSelection) selection.erase (std::remove (selection.begin(), selection.end(), n), selection.end());
                    else selection.push_back (n);
                }
                else if (! inSelection)
                    selection = { n };
                mode = Mode::moveNodes;
                moveStart.clear();
                for (const auto s : selection)
                    if (const auto* node = findNode (s); node != nullptr && ! isDevice (s))
                        moveStart[s] = node->world.getPosition();
                repaint();
                return;
            }

            if (! e.mods.isShiftDown())
                selection.clear();
            mode = Mode::box;
            boxStart = pos;
            boxEnd = pos;
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            const auto pos = e.position;
            if (! dragged && pos.getDistanceFrom (downPos) < 4.0f)
                return;
            dragged = true;
            dragPos = pos;

            switch (mode)
            {
                case Mode::pan:
                    pan = panStart + (pos - downPos);
                    break;
                case Mode::level:
                {
                    const auto& cb = cables[static_cast<size_t> (activeCable)];
                    auto& sends = studio.project().mixer[static_cast<size_t> (cb.from)].sends;
                    if (cb.sendIndex < static_cast<int> (sends.size()))
                    {
                        const auto steps = (downPos.y - pos.y) / 4.0f * (e.mods.isShiftDown() ? 0.1f : 0.5f);
                        sends[static_cast<size_t> (cb.sendIndex)].level = stepDb (levelStart, steps);
                        studio.changed();
                    }
                    break;
                }
                case Mode::cablePending:
                {
                    // Pick up the end of the cable nearest to where it was grabbed: its plug.
                    const auto& cb = cables[static_cast<size_t> (activeCable)];
                    mode = Mode::replug;
                    patchFrom = cb.from;
                    patchKind = cb.kind;
                    patchStart = cb.start;
                    break;
                }
                case Mode::patch:
                case Mode::replug:
                    hoverTarget = nodeAt (pos);
                    break;
                case Mode::moveNodes:
                    for (auto& [id, start] : moveStart)
                        if (auto* node = findNode (id))
                            node->world.setPosition (start + (pos - downPos) / zoom);
                    break;
                case Mode::box:
                {
                    boxEnd = pos;
                    selection.clear();
                    for (const auto& n : nodes)
                        if (! isDevice (n.id) && toScreen (n.world).intersects (boxRect()))
                            selection.push_back (n.id);
                    break;
                }
                case Mode::none:
                    break;
            }
            repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const auto finished = mode;
            mode = Mode::none;
            const auto pos = e.position;

            if (finished == Mode::level && dragged)
            {
                studio.checkpointFrom (std::move (levelBefore));
                studio.changed();
            }
            else if (finished == Mode::moveNodes && dragged)
                commitMove();
            else if ((finished == Mode::patch || finished == Mode::replug) && dragged)
                dropPatch (finished == Mode::replug, pos);

            hoverTarget = -1;
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const auto pos = e.position;
            if (const auto l = labelAt (pos); l >= 0)
            {
                const auto cb = cables[static_cast<size_t> (l)];
                const auto& s = studio.project().mixer[static_cast<size_t> (cb.from)].sends[static_cast<size_t> (cb.sendIndex)];
                typer.open (cb.label.toNearestInt(), s.level, [this, cb] (float gain) { setSendLevel (studio, cb.from, cb.sendIndex, gain); });
                return;
            }
            // Double-click a channel: its strip opens on top, to change level and effects
            // without leaving Routing (ADR-0087). Rename is in the node's menu.
            if (const auto n = nodeAt (pos); n >= 0 && ! isDevice (n))
                FloatingStrip::show (studio, n);
            else if (n < 0 && cableAt (pos) < 0)
                showCanvasMenu (pos);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            const auto pos = e.position;
            if (const auto l = labelAt (pos); l >= 0 && ! e.mods.isCommandDown())
            {
                const auto cb = cables[static_cast<size_t> (l)];
                auto& sends = studio.project().mixer[static_cast<size_t> (cb.from)].sends;
                if (cb.sendIndex >= static_cast<int> (sends.size()))
                    return;
                // One undo step per burst of scrolling on the same send.
                const auto now = juce::Time::getMillisecondCounter();
                if (now - lastWheel > 700 || wheelCable != l)
                    studio.checkpoint();
                lastWheel = now;
                wheelCable = l;
                auto& s = sends[static_cast<size_t> (cb.sendIndex)];
                s.level = stepDb (s.level, (w.deltaY > 0 ? 1.0f : -1.0f) * (e.mods.isShiftDown() ? 0.1f : 1.0f));
                studio.changed();
                return;
            }
            if (e.mods.isCommandDown())
            {
                const auto old = zoom;
                zoom = juce::jlimit (0.3f, 2.0f, zoom * (w.deltaY > 0 ? 1.1f : 1.0f / 1.1f));
                pan = pos - (pos - pan) * (zoom / old);
            }
            else
            {
                auto dx = w.deltaX, dy = w.deltaY;
                if (e.mods.isShiftDown()) std::swap (dx, dy);
                pan += juce::Point<float> (dx, dy) * 240.0f;
            }
            repaint();
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (studio.typingKey (key))   // the typing keyboard plays in every view (ADR-0072)
                return true;
            if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
            {
                if (selectedCable >= 0 && selectedCable < static_cast<int> (cables.size()))
                {
                    unplug (cables[static_cast<size_t> (selectedCable)]);
                    selectedCable = -1;
                    return true;
                }
                deleteSelectedBuses();
                return true;
            }
            if (key == juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0))
            {
                selection.clear();
                for (const auto& n : nodes)
                    if (n.id > 0 && ! isDevice (n.id))
                        selection.push_back (n.id);
                repaint();
                return true;
            }
            if (key == juce::KeyPress ('g', juce::ModifierKeys::commandModifier, 0))
            {
                groupSelection();
                return true;
            }
            if (key == juce::KeyPress::escapeKey)
            {
                selection.clear();
                selectedCable = -1;
                repaint();
                return true;
            }
            return false;
        }

    private:
        enum class Mode { none, pan, level, cablePending, patch, replug, moveNodes, box };
        enum class CableKind { output, send, key };
        enum class JackKind { in, out, send, key };

        struct Node
        {
            int id = 0;
            juce::Rectangle<float> world;
        };

        struct Cable
        {
            CableKind kind = CableKind::output;
            int from = 0, to = 0, sendIndex = -1;
            model::Id effect = model::invalidId;
            juce::Path path;                     ///< screen coordinates
            juce::Point<float> start, end;       ///< screen coordinates of the two plugs
            juce::Rectangle<float> label;        ///< send level pill (screen)
            bool live = true;
        };

        struct Jack
        {
            int node = -1;
            JackKind kind = JackKind::in;
        };

        // ------------------------------------------------------------------ geometry
        [[nodiscard]] juce::Point<float> toScreen (juce::Point<float> p) const { return p * zoom + pan; }
        [[nodiscard]] juce::Rectangle<float> toScreen (juce::Rectangle<float> r) const
        {
            return { r.getX() * zoom + pan.x, r.getY() * zoom + pan.y, r.getWidth() * zoom, r.getHeight() * zoom };
        }
        [[nodiscard]] juce::Point<float> toWorld (juce::Point<float> p) const { return (p - pan) / zoom; }

        [[nodiscard]] juce::Rectangle<float> boxRect() const
        {
            return juce::Rectangle<float> (boxStart, boxEnd);
        }

        Node* findNode (int id)
        {
            for (auto& n : nodes)
                if (n.id == id)
                    return &n;
            return nullptr;
        }

        void layoutNodes()
        {
            const auto& song = studio.project();
            const auto n = static_cast<int> (song.mixer.size());
            const auto columns = model::routing::graphColumns (song);
            int last = 0;
            for (const auto c : columns)
                last = std::max (last, c);

            // Automatic places: one column per routing depth, channels in number order.
            std::map<int, std::vector<int>> perColumn;
            for (int c = 1; c < n; ++c)
                perColumn[columns[static_cast<size_t> (c)]].push_back (c);
            const auto pairs = devicePairs (studio);
            std::vector<int> outputs { 0 };
            for (const auto k : pairs)
                outputs.push_back (deviceNode + k);
            size_t tallest = outputs.size();
            for (const auto& [col, list] : perColumn)
                tallest = std::max (tallest, list.size());

            auto place = [&] (int col, size_t row, size_t count)
            {
                const auto top = margin + (static_cast<float> (tallest) - static_cast<float> (count)) * rowGap * 0.5f;
                return juce::Point<float> (margin + static_cast<float> (col) * columnGap, top + static_cast<float> (row) * rowGap);
            };

            std::vector<Node> next;
            for (const auto& [col, list] : perColumn)
                for (size_t i = 0; i < list.size(); ++i)
                {
                    const auto c = list[i];
                    const auto& m = song.mixer[static_cast<size_t> (c)];
                    const auto p = m.graphX >= 0.0f ? juce::Point<float> (m.graphX, m.graphY) : place (col, i, list.size());
                    next.push_back ({ c, { p.x, p.y, nodeWidth, nodeHeight } });
                }
            for (size_t i = 0; i < outputs.size(); ++i)
            {
                auto p = place (last, i, outputs.size());
                if (outputs[i] == 0 && n > 0 && song.mixer[0].graphX >= 0.0f)
                    p = { song.mixer[0].graphX, song.mixer[0].graphY };
                next.push_back ({ outputs[i], { p.x, p.y, nodeWidth, nodeHeight } });
            }
            nodes = std::move (next);
            selection.erase (std::remove_if (selection.begin(), selection.end(), [this] (int id) { return findNode (id) == nullptr; }), selection.end());
        }

        [[nodiscard]] juce::Point<float> jackPoint (int node, JackKind kind)
        {
            const auto* n = findNode (node);
            if (n == nullptr)
                return {};
            const auto r = toScreen (n->world);
            switch (kind)
            {
                case JackKind::in:   return { r.getX(), r.getY() + r.getHeight() * 0.4f };
                case JackKind::key:  return { r.getX(), r.getY() + r.getHeight() * 0.78f };
                case JackKind::out:  return { r.getRight(), r.getY() + r.getHeight() * 0.4f };
                case JackKind::send: return { r.getRight(), r.getY() + r.getHeight() * 0.78f };
            }
            return {};
        }

        [[nodiscard]] bool hasJack (int node, JackKind kind) const
        {
            if (isDevice (node))
                return kind == JackKind::in;
            if (node == 0)
                return kind == JackKind::in;
            if (kind == JackKind::key)
                return ! keyableEffects (studio, node).empty();
            return true;
        }

        Jack jackAt (juce::Point<float> pos)
        {
            const auto radius = std::max (8.0f, 9.0f * zoom);
            for (auto it = nodes.rbegin(); it != nodes.rend(); ++it)
                for (const auto kind : { JackKind::out, JackKind::send, JackKind::key, JackKind::in })
                    if (hasJack (it->id, kind) && jackPoint (it->id, kind).getDistanceFrom (pos) <= radius)
                        return { it->id, kind };
            return {};
        }

        int nodeAt (juce::Point<float> pos) const
        {
            for (auto it = nodes.rbegin(); it != nodes.rend(); ++it)
                if (toScreen (it->world).expanded (4.0f).contains (pos))
                    return it->id;
            return -1;
        }

        int labelAt (juce::Point<float> pos) const
        {
            for (size_t i = 0; i < cables.size(); ++i)
                if (cables[i].kind == CableKind::send && cables[i].label.expanded (2.0f).contains (pos))
                    return static_cast<int> (i);
            return -1;
        }

        int cableAt (juce::Point<float> pos) const
        {
            int best = -1;
            float bestDistance = 6.0f;
            for (size_t i = 0; i < cables.size(); ++i)
            {
                juce::Point<float> nearest;
                cables[i].path.getNearestPoint (pos, nearest);
                const auto d = nearest.getDistanceFrom (pos);
                if (d < bestDistance)
                {
                    bestDistance = d;
                    best = static_cast<int> (i);
                }
            }
            return best;
        }

        static juce::Path curve (juce::Point<float> a, juce::Point<float> b)
        {
            juce::Path p;
            const auto dx = std::max (40.0f, std::abs (b.x - a.x) * 0.5f);
            p.startNewSubPath (a);
            p.cubicTo (a.translated (dx, 0.0f), b.translated (-dx, 0.0f), b);
            return p;
        }

        void buildCables()
        {
            cables.clear();
            const auto& song = studio.project();
            const auto graph = song.mixGraph();
            const auto n = static_cast<int> (song.mixer.size());
            for (int c = 1; c < n; ++c)
            {
                const auto& m = song.mixer[static_cast<size_t> (c)];
                const bool audible = c < static_cast<int> (graph.audible.size()) && graph.audible[static_cast<size_t> (c)];
                if (m.directOut >= 0)
                {
                    Cable cb;
                    cb.kind = CableKind::output;
                    cb.from = c;
                    cb.to = m.directOut > 0 ? deviceNode + m.directOut : m.output;
                    cb.live = audible;
                    addCable (cb, JackKind::out, JackKind::in);
                }
                for (size_t s = 0; s < m.sends.size(); ++s)
                {
                    Cable cb;
                    cb.kind = CableKind::send;
                    cb.from = c;
                    cb.to = m.sends[s].target;
                    cb.sendIndex = static_cast<int> (s);
                    cb.live = audible && ! m.sends[s].muted;
                    addCable (cb, JackKind::send, JackKind::in);
                }
                for (const auto& e : m.effects)
                    if (e.sidechain > 0 && e.sidechain < n && e.sidechain != c)
                    {
                        Cable cb;
                        cb.kind = CableKind::key;
                        cb.from = c;          // the keyed channel owns the cable...
                        cb.to = e.sidechain;  // ...and its plug sits in the key source
                        cb.effect = e.id;
                        // Drawn from the source's output side into this node's key jack.
                        if (findNode (cb.to) == nullptr || findNode (c) == nullptr)
                            continue;
                        cb.start = jackPoint (c, JackKind::key);
                        cb.end = jackPoint (cb.to, JackKind::out);
                        cb.path = curve (cb.end, cb.start);
                        cables.push_back (std::move (cb));
                    }
            }
        }

        void addCable (Cable cb, JackKind fromJack, JackKind toJack)
        {
            if (findNode (cb.from) == nullptr || findNode (cb.to) == nullptr)
                return;
            cb.start = jackPoint (cb.from, fromJack);
            cb.end = jackPoint (cb.to, toJack);
            cb.path = curve (cb.start, cb.end);
            if (cb.kind == CableKind::send)
            {
                const auto mid = cb.path.getPointAlongPath (cb.path.getLength() * 0.5f);
                cb.label = juce::Rectangle<float> (58.0f, 20.0f).withCentre (mid);
            }
            cables.push_back (std::move (cb));
        }

        // ------------------------------------------------------------------ drawing
        void paintGrid (juce::Graphics& g) const
        {
            const auto step = 32.0f * zoom;
            if (step < 10.0f)
                return;
            g.setColour (colour::gridStep);
            const auto ox = std::fmod (pan.x, step), oy = std::fmod (pan.y, step);
            for (auto x = ox; x < static_cast<float> (getWidth()); x += step)
                for (auto y = oy; y < static_cast<float> (getHeight()); y += step)
                    g.fillRect (x, y, 1.5f, 1.5f);
        }

        void paintCable (juce::Graphics& g, const Cable& cb, bool highlighted) const
        {
            const bool fromSelected = std::find (selection.begin(), selection.end(), cb.from) != selection.end()
                                   || std::find (selection.begin(), selection.end(), cb.to) != selection.end();
            // Cables take the colour of the part they carry (ADR-0087), like the tracks; the
            // highlighted or selected ones are drawn thicker rather than recoloured.
            auto c = cb.kind == CableKind::key ? colour::solo : partColour (studio.project(), cb.from, colour::textDim);
            if (! cb.live && ! highlighted)
                c = colour::textFaint;
            const auto width = (highlighted ? 2.8f : fromSelected ? 2.4f : 1.8f) * std::max (0.75f, zoom);
            g.setColour (c);
            if (cb.kind == CableKind::output)
                g.strokePath (cb.path, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            else
            {
                juce::Path dashed;
                const float send[] { 7.0f, 5.0f }, key[] { 2.0f, 4.0f };
                juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)
                    .createDashedStroke (dashed, cb.path, cb.kind == CableKind::send ? send : key, 2);
                g.fillPath (dashed);
            }
            // Plug: a small arrow head at the receiving end.
            const auto tip = cb.kind == CableKind::key ? cb.start : cb.end;
            juce::Path head;
            head.addTriangle (tip.translated (-7.0f, -4.5f), tip.translated (-7.0f, 4.5f), tip);
            g.fillPath (head);
        }

        void paintSendLabel (juce::Graphics& g, const Cable& cb, bool hovered) const
        {
            const auto& m = studio.project().mixer[static_cast<size_t> (cb.from)];
            if (cb.sendIndex >= static_cast<int> (m.sends.size()))
                return;
            const auto& s = m.sends[static_cast<size_t> (cb.sendIndex)];
            g.setColour (hovered ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (cb.label, cb.label.getHeight() * 0.5f);
            g.setColour (hovered ? colour::accent : colour::line);
            g.drawRoundedRectangle (cb.label.reduced (0.5f), cb.label.getHeight() * 0.5f, 1.0f);
            g.setColour (s.muted ? colour::textFaint : colour::text);
            g.setFont (monoFont (type::caption));
            g.drawText (s.muted ? juce::String ("muted") : sendText (s), cb.label, juce::Justification::centred, false);
        }

        void paintNode (juce::Graphics& g, const Node& n, const model::MixGraph& graph) const
        {
            const auto& song = studio.project();
            const auto r = toScreen (n.world);
            if (! r.intersects (getLocalBounds().toFloat().expanded (20.0f)))
                return;
            const bool selected = std::find (selection.begin(), selection.end(), n.id) == selection.end() ? false : true;
            const bool device = isDevice (n.id);
            const bool available = ! device || pairOf (n.id) <= studio.player().deviceOutputPairs();
            const bool audible = device || n.id >= static_cast<int> (graph.audible.size()) || graph.audible[static_cast<size_t> (n.id)];

            g.setColour (n.id == 0 || device ? colour::raised.brighter (0.04f) : colour::raised);
            g.fillRoundedRectangle (r, size::radius);
            const auto part = device ? colour::textDim : partColour (song, n.id, n.id == 0 ? colour::accent : colour::textFaint);
            if (! device)
            {
                // The part colour along the left edge, as on the track headers (ADR-0087).
                juce::Graphics::ScopedSaveState clip (g);
                juce::Path shape;
                shape.addRoundedRectangle (r, size::radius);
                g.reduceClipRegion (shape);
                g.setColour (part);
                g.fillRect (r.withWidth (4.0f * std::max (0.75f, zoom)));
            }

            juce::Colour border = selected ? colour::accent : colour::line;
            float borderWidth = selected ? 1.6f : 1.0f;
            if ((mode == Mode::patch || mode == Mode::replug) && dragged && hoverTarget == n.id)
            {
                border = targetRefusal (n.id).isEmpty() ? colour::success : colour::danger;
                borderWidth = 2.0f;
            }
            g.setColour (border);
            g.drawRoundedRectangle (r.reduced (0.5f), size::radius, borderWidth);

            // Text scales with the zoom, but never below a readable size.
            const auto scale = juce::jlimit (0.8f, 1.3f, zoom);
            auto inner = r.reduced (10.0f * zoom, 7.0f * zoom);
            auto top = inner.removeFromTop (18.0f * scale);

            const auto badgeText = n.id == 0 ? juce::String ("M") : device ? juce::String (juce::CharPointer_UTF8 ("\xe2\x87\xa5")) : juce::String (n.id);
            g.setFont (monoFont (type::caption * scale));
            const auto badgeWidth = std::max (18.0f * scale, juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), badgeText) + 8.0f);
            auto badge = top.removeFromLeft (badgeWidth);
            g.setColour (n.id == 0 ? colour::accent : device ? colour::control : colour::control.interpolatedWith (part, 0.35f));
            g.fillRoundedRectangle (badge, size::radiusSmall);
            g.setColour (n.id == 0 ? colour::onAccent : device ? colour::textDim : colour::text);
            g.drawText (badgeText, badge, juce::Justification::centred, false);
            top.removeFromLeft (6.0f);
            if (! device && n.id > 0)
            {
                // The part's instrument icon (ADR-0097) after the number, when it matches one.
                const auto icon = model::icons::forChannel (song, n.id);
                const auto box = top.withWidth (top.getHeight());
                if (icon.valid() && ui::drawInstrumentIcon (g, icon, box))
                    top.removeFromLeft (box.getWidth() + 4.0f);
            }

            if (! device && n.id > 0)
            {
                const auto& m = song.mixer[static_cast<size_t> (n.id)];
                auto tag = [&] (const char* t, juce::Colour c)
                {
                    auto box = top.removeFromRight (16.0f * scale);
                    g.setColour (c.withAlpha (0.22f));
                    g.fillRoundedRectangle (box, size::radiusSmall);
                    g.setColour (c);
                    g.setFont (font (type::caption * scale, Weight::semibold));
                    g.drawText (t, box, juce::Justification::centred, false);
                    top.removeFromRight (3.0f);
                };
                if (m.solo) tag ("S", colour::solo);
                if (m.muted) tag ("M", colour::mute);
            }

            g.setColour (audible ? colour::text : colour::textFaint);
            g.setFont (font (type::label * scale, Weight::semibold));
            g.drawText (channelName (song, n.id), top, juce::Justification::centredLeft, true);

            inner.removeFromTop (3.0f * scale);
            g.setFont (font (type::caption * scale));
            g.setColour (colour::textDim);
            g.drawText (describe (n.id, available), inner.removeFromTop (15.0f * scale), juce::Justification::centredLeft, true);

            // Level along the bottom edge.
            if (! device && n.id < static_cast<int> (levels.size()))
            {
                const auto level = levels[static_cast<size_t> (n.id)];
                auto bar = r.reduced (10.0f * zoom, 0.0f).removeFromBottom (5.0f * zoom).withTrimmedBottom (2.0f * zoom);
                g.setColour (colour::meterTrack);
                g.fillRoundedRectangle (bar, 1.5f);
                if (level > 0.0f)
                {
                    g.setColour (meterColour (level));
                    g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * meterPosition (level)), 1.5f);
                }
            }

            // Jacks.
            for (const auto kind : { JackKind::in, JackKind::out, JackKind::send, JackKind::key })
            {
                if (! const_cast<Graph*> (this)->hasJack (n.id, kind))
                    continue;
                const auto p = const_cast<Graph*> (this)->jackPoint (n.id, kind);
                const auto radius = std::max (3.5f, 5.0f * zoom);
                auto dot = juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (p);
                g.setColour (colour::panel);
                g.fillEllipse (dot);
                const auto c = kind == JackKind::key ? colour::solo : kind == JackKind::send ? colour::accent
                             : kind == JackKind::out && ! device ? part : colour::textDim;
                g.setColour (c);
                if (kind == JackKind::out || kind == JackKind::in)
                    g.fillEllipse (dot.reduced (1.5f));
                else
                    g.drawEllipse (dot.reduced (1.0f), 1.6f);
            }
        }

        [[nodiscard]] juce::String describe (int id, bool available) const
        {
            const auto& song = studio.project();
            if (isDevice (id))
                return available ? juce::String ("Past the master") : juce::String ("Not on this device");
            if (id == 0)
                return "To device outputs 1/2";
            const auto& m = song.mixer[static_cast<size_t> (id)];
            if (m.directOut < 0)
                return "Silent: goes nowhere";
            juce::StringArray parts;
            const auto users = model::routing::usersOf (song, id);
            parts.add (users == 0 ? juce::String ("Bus") : juce::String (users) + (users == 1 ? " source" : " sources"));
            if (! m.effects.empty())
                parts.add (m.effects.size() == 1 ? effectName (m.effects.front()) : juce::String (m.effects.size()) + " effects");
            if (! m.sends.empty())
                parts.add (juce::String (m.sends.size()) + (m.sends.size() == 1 ? " send" : " sends"));
            return parts.joinIntoString (juce::String::fromUTF8 (" \xc2\xb7 "));
        }

        [[nodiscard]] juce::String targetRefusal (int target) const
        {
            const auto& song = studio.project();
            if (patchKind == CableKind::key)
            {
                if (isDevice (target) || target <= 0)
                    return "A key comes from a mixer channel";
                if (target == patchFrom)
                    return "A channel already keys itself";
                return song.canRoute (target, patchFrom) ? juce::String() : juce::String ("That would make a loop");
            }
            if (mode == Mode::replug && patchKind == CableKind::send && activeCable >= 0)
            {
                auto test = song;
                if (model::routing::retargetSend (test, patchFrom, cables[static_cast<size_t> (activeCable)].sendIndex, target))
                    return {};
                return refusal (song, patchFrom, target, true);
            }
            return refusal (song, patchFrom, target, patchKind == CableKind::send);
        }

        void paintPatchPreview (juce::Graphics& g) const
        {
            if (! dragged)
                return;
            auto end = dragPos;
            if (hoverTarget >= 0)
                end = const_cast<Graph*> (this)->jackPoint (hoverTarget, patchKind == CableKind::key ? JackKind::out : JackKind::in);
            const auto refused = hoverTarget >= 0 ? targetRefusal (hoverTarget) : juce::String();
            g.setColour (hoverTarget < 0 ? colour::accent : refused.isEmpty() ? colour::success : colour::danger);
            g.strokePath (curve (patchStart, end), juce::PathStrokeType (2.2f));

            juce::String text;
            const auto& song = studio.project();
            if (hoverTarget >= 0)
                text = refused.isNotEmpty() ? refused
                     : patchKind == CableKind::key  ? "Key from " + channelName (song, hoverTarget)
                     : patchKind == CableKind::send ? "Send to " + channelName (song, hoverTarget)
                                                     : "Output to " + channelName (song, hoverTarget);
            else
                text = "Drop on a node, or on empty space for a new bus";
            g.setFont (font (type::label, Weight::medium));
            const auto w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 20.0f;
            auto pill = juce::Rectangle<float> (w, 24.0f).withPosition (dragPos.translated (14.0f, 14.0f));
            g.setColour (colour::raised);
            g.fillRoundedRectangle (pill, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (pill.reduced (0.5f), 12.0f, 1.0f);
            g.setColour (colour::text);
            g.drawText (text, pill, juce::Justification::centred, false);
        }

        // ------------------------------------------------------------------ edits
        void commitMove()
        {
            auto before = studio.project();
            auto& mixer = studio.project().mixer;
            for (const auto& [id, start] : moveStart)
                if (const auto* node = findNode (id); node != nullptr && id >= 0 && id < static_cast<int> (mixer.size()))
                {
                    mixer[static_cast<size_t> (id)].graphX = std::round (node->world.getX());
                    mixer[static_cast<size_t> (id)].graphY = std::round (node->world.getY());
                }
            studio.checkpointFrom (std::move (before));
            studio.changed();
        }

        void dropPatch (bool replug, juce::Point<float> pos)
        {
            const auto target = nodeAt (pos);
            const auto from = patchFrom;
            const auto sendIndex = replug && activeCable >= 0 ? cables[static_cast<size_t> (activeCable)].sendIndex : -1;
            const auto effect = replug && activeCable >= 0 ? cables[static_cast<size_t> (activeCable)].effect : model::invalidId;
            const auto kind = patchKind;
            hoverTarget = -1;

            if (target < 0)
            {
                dropOnEmpty (from, kind, replug, sendIndex, effect, toWorld (pos));
                return;
            }
            if (const auto why = targetRefusal (target); why.isNotEmpty())
            {
                studio.setMessage (why);
                return;
            }
            switch (kind)
            {
                case CableKind::output:
                    apply (studio, [=] (model::Project& p)
                    {
                        return isDevice (target) ? model::routing::setDirectOut (p, from, pairOf (target))
                                                 : model::routing::setOutput (p, from, target);
                    }, "That route would make a loop");
                    break;
                case CableKind::send:
                    if (replug)
                        apply (studio, [=] (model::Project& p) { return model::routing::retargetSend (p, from, sendIndex, target); }, "That send cannot go there");
                    else
                        apply (studio, [=] (model::Project& p) { return model::routing::addSend (p, from, target, juce::Decibels::decibelsToGain (-6.0f)); },
                               "That send cannot go there");
                    break;
                case CableKind::key:
                    chooseKeyedEffect (from, effect, [this, from, target] (model::Id fx)
                    {
                        apply (studio, [=] (model::Project& p) { return model::routing::setSidechain (p, from, fx, target); }, "That key would make a loop");
                    });
                    break;
            }
        }

        void chooseKeyedEffect (int channel, model::Id known, std::function<void (model::Id)> then)
        {
            if (known != model::invalidId)
            {
                then (known);
                return;
            }
            const auto effects = keyableEffects (studio, channel);
            if (effects.size() == 1)
            {
                then (effects.front()->id);
                return;
            }
            juce::PopupMenu menu;
            menu.addSectionHeader ("Which effect is keyed?");
            int slot = 1;
            for (const auto* e : effects)
                menu.addItem (juce::String (slot++) + "  " + effectName (*e), [then, id = e->id] { then (id); });
            showMenu (menu);
        }

        void dropOnEmpty (int from, CableKind kind, bool replug, int sendIndex, model::Id effect, juce::Point<float> world)
        {
            juce::PopupMenu menu;
            const auto at = world - juce::Point<float> (0.0f, nodeHeight * 0.4f);
            if (kind == CableKind::key)
            {
                if (replug)
                    menu.addItem ("Remove the key (the effect keys itself)", [this, from, effect]
                    {
                        apply (studio, [=] (model::Project& p) { return model::routing::setSidechain (p, from, effect, -1); });
                    });
                else
                    return;
                showMenu (menu);
                return;
            }
            if (kind == CableKind::output)
            {
                menu.addSectionHeader ("Output of " + channelName (studio.project(), from));
                addNewBusItems (menu, studio, [from] (model::Project& p, int bus) { return model::routing::setOutput (p, from, bus); }, at);
                menu.addSeparator();
                menu.addItem ("None (silent)", [this, from]
                {
                    apply (studio, [=] (model::Project& p) { return model::routing::setDirectOut (p, from, -1); });
                });
            }
            else
            {
                menu.addSectionHeader ("Send from " + channelName (studio.project(), from));
                if (replug)
                    addNewBusItems (menu, studio, [from, sendIndex] (model::Project& p, int bus) { return model::routing::retargetSend (p, from, sendIndex, bus); }, at);
                else
                    addNewBusItems (menu, studio, [from] (model::Project& p, int bus)
                    {
                        return model::routing::addSend (p, from, bus, juce::Decibels::decibelsToGain (-6.0f));
                    }, at);
                if (replug)
                {
                    menu.addSeparator();
                    menu.addItem ("Remove send", [this, from, sendIndex]
                    {
                        apply (studio, [=] (model::Project& p)
                        {
                            auto& sends = p.mixer[static_cast<size_t> (from)].sends;
                            if (sendIndex >= static_cast<int> (sends.size())) return false;
                            sends.erase (sends.begin() + sendIndex);
                            p.pruneAutomation();
                            return true;
                        });
                    });
                }
            }
            showMenu (menu);
        }

        void unplug (const Cable& cb)
        {
            const auto from = cb.from;
            switch (cb.kind)
            {
                case CableKind::output:
                    if (apply (studio, [=] (model::Project& p) { return model::routing::setDirectOut (p, from, -1); }))
                        studio.setMessage (channelName (studio.project(), from) + " now plays nowhere. Undo brings it back.");
                    break;
                case CableKind::send:
                {
                    const auto index = cb.sendIndex;
                    apply (studio, [=] (model::Project& p)
                    {
                        auto& sends = p.mixer[static_cast<size_t> (from)].sends;
                        if (index >= static_cast<int> (sends.size())) return false;
                        sends.erase (sends.begin() + index);
                        p.pruneAutomation();
                        return true;
                    });
                    break;
                }
                case CableKind::key:
                {
                    const auto fx = cb.effect;
                    apply (studio, [=] (model::Project& p) { return model::routing::setSidechain (p, from, fx, -1); });
                    break;
                }
            }
        }

        void deleteSelectedBuses()
        {
            std::vector<int> doomed;
            for (const auto id : selection)
                if (id > 0 && ! isDevice (id) && model::routing::usersOf (studio.project(), id) == 0)
                    doomed.push_back (id);
            if (doomed.empty())
            {
                if (! selection.empty())
                    studio.setMessage ("Only buses nothing plays through can be deleted");
                return;
            }
            std::sort (doomed.rbegin(), doomed.rend());   // highest first, so numbers stay valid
            apply (studio, [doomed] (model::Project& p)
            {
                for (const auto c : doomed)
                    if (! model::routing::removeChannel (p, c))
                        return false;
                return true;
            });
            selection.clear();
        }

        [[nodiscard]] std::vector<int> selectedChannels() const
        {
            std::vector<int> out;
            for (const auto id : selection)
                if (id > 0 && ! isDevice (id))
                    out.push_back (id);
            std::sort (out.begin(), out.end());
            return out;
        }

        void groupSelection()
        {
            const auto list = selectedChannels();
            if (list.empty())
                return;
            int bus = -1;
            if (apply (studio, [list, &bus] (model::Project& p) { bus = model::routing::routeToNewGroup (p, list); return bus > 0; },
                       "Those channels cannot share one group without a loop"))
            {
                selection = { bus };
                studio.setMessage (juce::String (list.size()) + " channels now play through " + channelName (studio.project(), bus));
            }
        }

        void rename (int channel)
        {
            const auto& m = studio.project().mixer[static_cast<size_t> (channel)];
            auto* w = new juce::AlertWindow ("Rename channel", {}, juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", juce::String::fromUTF8 (m.name.c_str()));
            w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([&studio = studio, channel, w] (int result)
            {
                if (result != 1)
                    return;
                const auto text = w->getTextEditorContents ("name").trim().toStdString();
                apply (studio, [=] (model::Project& p)
                {
                    if (channel >= static_cast<int> (p.mixer.size())) return false;
                    p.mixer[static_cast<size_t> (channel)].name = text;
                    return true;
                });
            }), true);
        }

        void showMenu (juce::PopupMenu menu)
        {
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ juce::Desktop::getMousePosition(), juce::Desktop::getMousePosition() }));
        }

        /** Output and send targets for one channel, with loops greyed out. */
        juce::PopupMenu targetsMenu (int channel, bool send)
        {
            const auto& song = studio.project();
            const auto& m = song.mixer[static_cast<size_t> (channel)];
            juce::PopupMenu menu;
            if (! send)
                menu.addItem ("Master", true, m.output == 0 && m.directOut == 0, [this, channel]
                {
                    apply (studio, [=] (model::Project& p) { return model::routing::setOutput (p, channel, 0); });
                });
            for (int c = 1; c < static_cast<int> (song.mixer.size()); ++c)
            {
                if (c == channel)
                    continue;
                const bool ok = refusal (song, channel, c, send).isEmpty();
                const bool ticked = ! send && m.output == c && m.directOut == 0;
                menu.addItem (juce::String (c) + "  " + channelName (song, c), ok, ticked, [this, channel, c, send]
                {
                    apply (studio, [=] (model::Project& p)
                    {
                        return send ? model::routing::addSend (p, channel, c, juce::Decibels::decibelsToGain (-6.0f))
                                    : model::routing::setOutput (p, channel, c);
                    }, "That route would make a loop");
                });
            }
            menu.addSeparator();
            if (send)
                addNewBusItems (menu, studio, [channel] (model::Project& p, int bus)
                {
                    return model::routing::addSend (p, channel, bus, juce::Decibels::decibelsToGain (-6.0f));
                });
            else
            {
                addNewBusItems (menu, studio, [channel] (model::Project& p, int bus) { return model::routing::setOutput (p, channel, bus); });
                menu.addSeparator();
                for (const auto k : devicePairs (studio))
                    menu.addItem ("Device outputs " + juce::String (k * 2 - 1) + "/" + juce::String (k * 2), true, m.directOut == k, [this, channel, k]
                    {
                        apply (studio, [=] (model::Project& p) { return model::routing::setDirectOut (p, channel, k); });
                    });
                menu.addItem ("None (silent)", true, m.directOut < 0, [this, channel]
                {
                    apply (studio, [=] (model::Project& p) { return model::routing::setDirectOut (p, channel, -1); });
                });
            }
            return menu;
        }

        void showNodeMenu (int id)
        {
            juce::PopupMenu menu;
            if (isDevice (id))
                return;
            const auto list = selectedChannels();
            if (list.size() > 1)
            {
                menu.addSectionHeader (juce::String (list.size()) + " channels");
                menu.addItem ("Route to a new group", [this] { groupSelection(); });
                juce::PopupMenu sendTo;
                const auto& song = studio.project();
                for (int c = 1; c < static_cast<int> (song.mixer.size()); ++c)
                {
                    int accepting = 0;
                    for (const auto s : list)
                        if (s != c && model::routing::canSendTo (song, s, c))
                            ++accepting;
                    sendTo.addItem (juce::String (c) + "  " + channelName (song, c) + (accepting > 0 && accepting < static_cast<int> (list.size()) ? " (" + juce::String (accepting) + ")" : juce::String()),
                                    accepting > 0, false, [this, list, c]
                    {
                        int added = 0;
                        if (apply (studio, [&] (model::Project& p) { added = model::routing::sendAll (p, list, c, juce::Decibels::decibelsToGain (-6.0f)); return added > 0; }))
                            studio.setMessage (juce::String (added) + " sends added to " + channelName (studio.project(), c));
                    });
                }
                sendTo.addSeparator();
                addNewBusItems (sendTo, studio, [list] (model::Project& p, int bus)
                {
                    return model::routing::sendAll (p, list, bus, juce::Decibels::decibelsToGain (-6.0f)) > 0;
                });
                menu.addSubMenu ("Send each to", sendTo);
                menu.addItem ("Mute all", [this, list]
                {
                    apply (studio, [list] (model::Project& p) { for (const auto c : list) p.mixer[static_cast<size_t> (c)].muted = true; return true; });
                });
                menu.addItem ("Unmute all", [this, list]
                {
                    apply (studio, [list] (model::Project& p) { for (const auto c : list) p.mixer[static_cast<size_t> (c)].muted = false; return true; });
                });
                menu.addSeparator();
                menu.addItem ("Delete the buses nothing plays through", [this] { deleteSelectedBuses(); });
                showMenu (menu);
                return;
            }

            const auto& song = studio.project();
            menu.addSectionHeader (channelName (song, id));
            if (id > 0)
            {
                const auto& m = song.mixer[static_cast<size_t> (id)];
                menu.addItem ("Rename...", [this, id] { rename (id); });
                menu.addSubMenu ("Output to", targetsMenu (id, false));
                menu.addSubMenu ("Send to", targetsMenu (id, true), m.sends.size() < static_cast<size_t> (model::MixerChannel::maxSends));
                menu.addSeparator();
                menu.addItem ("Mute", true, m.muted, [this, id]
                {
                    apply (studio, [id] (model::Project& p) { auto& mc = p.mixer[static_cast<size_t> (id)]; mc.muted = ! mc.muted; return true; });
                });
                menu.addItem ("Solo", true, m.solo, [this, id]
                {
                    apply (studio, [id] (model::Project& p) { auto& mc = p.mixer[static_cast<size_t> (id)]; mc.solo = ! mc.solo; return true; });
                });
            }
            menu.addItem ("Mixer strip on top (double-click)", [this, id] { FloatingStrip::show (studio, id); });
            menu.addItem ("Show in the mixer", [this, id] { if (owner.onShowInMixer) owner.onShowInMixer (id); });
            if (id > 0)
            {
                const auto users = model::routing::usersOf (song, id);
                menu.addSeparator();
                menu.addItem (users == 0 ? juce::String ("Delete bus") : "Delete bus (" + juce::String (users) + " still play through it)", users == 0, false, [this, id]
                {
                    apply (studio, [id] (model::Project& p) { return model::routing::removeChannel (p, id); });
                    selection.clear();
                });
            }
            showMenu (menu);
        }

        void showCableMenu (int index)
        {
            const auto cb = cables[static_cast<size_t> (index)];
            selectedCable = index;
            repaint();
            if (cb.kind == CableKind::send)
            {
                showMenu (sendMenu (studio, cb.from, cb.sendIndex));
                return;
            }
            juce::PopupMenu menu;
            if (cb.kind == CableKind::key)
            {
                menu.addSectionHeader ("Key of " + channelName (studio.project(), cb.from));
                menu.addItem ("Remove the key", [this, cb] { unplug (cb); });
            }
            else
            {
                menu.addSectionHeader ("Output of " + channelName (studio.project(), cb.from));
                menu.addSubMenu ("Re-route to", targetsMenu (cb.from, false));
                menu.addItem ("Unplug (silent)", [this, cb] { unplug (cb); });
            }
            showMenu (menu);
        }

        void showCanvasMenu (juce::Point<float> pos)
        {
            juce::PopupMenu menu;
            addNewBusItems (menu, studio, nullptr, toWorld (pos) - juce::Point<float> (nodeWidth * 0.5f, nodeHeight * 0.5f));
            menu.addSeparator();
            menu.addItem ("Arrange automatically", [this] { owner.autoLayout(); });
            menu.addItem ("Zoom to fit", [this] { fit(); });
            showMenu (menu);
        }

        RoutingView& owner;
        Studio& studio;
        LevelTyper typer;
        std::vector<Node> nodes;
        std::vector<Cable> cables;
        std::vector<int> selection;
        std::vector<float> levels;
        std::map<int, juce::Point<float>> moveStart;
        float zoom = 1.0f;
        juce::Point<float> pan { 0.0f, 0.0f }, panStart, downPos, dragPos, boxStart, boxEnd, patchStart;
        Mode mode = Mode::none;
        CableKind patchKind = CableKind::output;
        int patchFrom = -1, hoverTarget = -1, activeCable = -1, selectedCable = -1, hoverCable = -1, hoverLabel = -1;
        bool dragged = false, fitted = false;
        model::Project levelBefore;
        float levelStart = 0.0f;
        juce::uint32 lastWheel = 0;
        int wheelCable = -1;
    };

    // =================================================================================
    class RoutingView::Matrix final : public juce::Component, public juce::TooltipClient
    {
    public:
        explicit Matrix (RoutingView& o) : studio (o.studio), typer (*this) {}

        void refresh()
        {
            const auto& song = studio.project();
            rows = static_cast<int> (song.mixer.size()) - 1;
            outputColumns.clear();
            outputColumns.push_back (0);
            for (int c = 1; c <= rows; ++c)
                outputColumns.push_back (c);
            for (const auto k : devicePairs (studio))
                outputColumns.push_back (deviceNode + k);
            outputColumns.push_back (noneColumn);
            const auto width = rowHeaderWidth + static_cast<int> (outputColumns.size()) * cell + groupGap + rows * cell + space::lg;
            const auto height = headerHeight + std::max (rows, 1) * rowHeight + space::lg;
            setSize (std::max (width, getParentWidth()), std::max (height, getParentHeight()));
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::canvas);
            const auto& song = studio.project();
            if (rows <= 0)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::body));
                g.drawText ("No mixer channels yet.", getLocalBounds(), juce::Justification::centred);
                return;
            }
            const auto hover = hit (getMouseXYRelative());

            // Group captions and column headers.
            g.setFont (font (type::caption, Weight::semibold));
            g.setColour (colour::textFaint);
            g.drawText ("OUTPUT", outputX (0), space::sm, static_cast<int> (outputColumns.size()) * cell, 14, juce::Justification::centredLeft);
            g.drawText ("SEND TO", sendX (1), space::sm, rows * cell, 14, juce::Justification::centredLeft);
            g.setFont (monoFont (type::caption));
            for (size_t i = 0; i < outputColumns.size(); ++i)
            {
                const auto col = outputColumns[i];
                const auto label = col == 0 ? juce::String ("M") : col == noneColumn ? juce::String ("off") : isDevice (col) ? juce::String (pairOf (col) * 2 - 1) + "/" + juce::String (pairOf (col) * 2) : juce::String (col);
                g.setColour (hover.column == static_cast<int> (i) && ! hover.send ? colour::text : colour::textDim);
                g.drawText (label, outputX (static_cast<int> (i)), headerHeight - 22, cell, 18, juce::Justification::centred);
            }
            for (int c = 1; c <= rows; ++c)
            {
                g.setColour (hover.column == c && hover.send ? colour::text : colour::textDim);
                g.drawText (juce::String (c), sendX (c), headerHeight - 22, cell, 18, juce::Justification::centred);
            }
            g.setColour (colour::hairline);
            g.fillRect (0, headerHeight - 1, getWidth(), 1);

            const auto graph = song.mixGraph();
            for (int r = 1; r <= rows; ++r)
            {
                const auto y = rowY (r);
                const auto& m = song.mixer[static_cast<size_t> (r)];
                if (hover.row == r)
                {
                    g.setColour (colour::control.withAlpha (0.35f));
                    g.fillRect (0, y, getWidth(), rowHeight);
                }
                // Row header: number and name.
                auto header = juce::Rectangle<int> (space::md, y, rowHeaderWidth - space::lg, rowHeight);
                g.setFont (monoFont (type::caption));
                g.setColour (colour::textDim);
                g.drawText (juce::String (r), header.removeFromLeft (22), juce::Justification::centredLeft);
                const bool audible = r < static_cast<int> (graph.audible.size()) && graph.audible[static_cast<size_t> (r)];
                g.setColour (audible ? colour::text : colour::textFaint);
                g.setFont (font (type::label, Weight::medium));
                g.drawText (channelName (song, r), header, juce::Justification::centredLeft, true);

                for (size_t i = 0; i < outputColumns.size(); ++i)
                    paintOutputCell (g, r, static_cast<int> (i), m, hover);
                for (int c = 1; c <= rows; ++c)
                    paintSendCell (g, r, c, m, hover);

                g.setColour (colour::hairline);
                g.fillRect (0, y + rowHeight - 1, getWidth(), 1);
            }
            g.setColour (colour::line);
            g.fillRect (sendX (1) - groupGap / 2, space::sm, 1, getHeight() - space::lg);
        }

        void mouseMove (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto h = hit (e.getPosition());
            dragging = false;
            if (h.row <= 0)
                return;
            const auto& song = studio.project();
            if (! h.send)
            {
                if (h.column < 0)
                    return;
                const auto col = outputColumns[static_cast<size_t> (h.column)];
                const auto r = h.row;
                if (col == noneColumn)
                    apply (studio, [=] (model::Project& p) { return model::routing::setDirectOut (p, r, -1); });
                else if (isDevice (col))
                    apply (studio, [=] (model::Project& p) { return model::routing::setDirectOut (p, r, pairOf (col)); });
                else
                    apply (studio, [=] (model::Project& p) { return model::routing::setOutput (p, r, col); }, refusal (song, r, col, false));
                return;
            }
            const auto index = sendIndex (h.row, h.column);
            if (e.mods.isPopupMenu())
            {
                if (index >= 0)
                    sendMenu (studio, h.row, index).showMenuAsync ({});
                return;
            }
            if (index >= 0)
            {
                dragging = true;
                dragRow = h.row;
                dragIndex = index;
                dragStartLevel = song.mixer[static_cast<size_t> (h.row)].sends[static_cast<size_t> (index)].level;
                dragBefore = song;
                return;
            }
            const auto r = h.row, c = h.column;
            apply (studio, [=] (model::Project& p) { return model::routing::addSend (p, r, c, juce::Decibels::decibelsToGain (-6.0f)); },
                   refusal (song, r, c, true));
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging || std::abs (e.getDistanceFromDragStartY()) < 3)
                return;
            auto& sends = studio.project().mixer[static_cast<size_t> (dragRow)].sends;
            if (dragIndex >= static_cast<int> (sends.size()))
                return;
            moved = true;
            sends[static_cast<size_t> (dragIndex)].level = stepDb (dragStartLevel, -static_cast<float> (e.getDistanceFromDragStartY()) / 4.0f * (e.mods.isShiftDown() ? 0.1f : 0.5f));
            studio.changed();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging && moved)
            {
                studio.checkpointFrom (std::move (dragBefore));
                studio.changed();
            }
            dragging = moved = false;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const auto h = hit (e.getPosition());
            if (! h.send || h.row <= 0)
                return;
            const auto index = sendIndex (h.row, h.column);
            if (index < 0)
                return;
            const auto row = h.row;
            typer.open (cellBounds (h.row, sendX (h.column)), studio.project().mixer[static_cast<size_t> (h.row)].sends[static_cast<size_t> (index)].level,
                        [this, row, index] (float gain) { setSendLevel (studio, row, index, gain); });
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            const auto h = hit (e.getPosition());
            const auto index = h.send && h.row > 0 ? sendIndex (h.row, h.column) : -1;
            if (index < 0)
            {
                Component::mouseWheelMove (e, w);   // let the viewport scroll
                return;
            }
            const auto now = juce::Time::getMillisecondCounter();
            if (now - lastWheel > 700 || wheelCell != h.row * 100 + h.column)
                studio.checkpoint();
            lastWheel = now;
            wheelCell = h.row * 100 + h.column;
            auto& s = studio.project().mixer[static_cast<size_t> (h.row)].sends[static_cast<size_t> (index)];
            s.level = stepDb (s.level, (w.deltaY > 0 ? 1.0f : -1.0f) * (e.mods.isShiftDown() ? 0.1f : 1.0f));
            studio.changed();
        }

        juce::String getTooltip() override
        {
            const auto h = hit (getMouseXYRelative());
            const auto& song = studio.project();
            if (h.row <= 0 || h.column < 0)
                return {};
            const auto from = channelName (song, h.row);
            if (! h.send)
            {
                const auto col = outputColumns[static_cast<size_t> (h.column)];
                if (col == noneColumn)
                    return "Click: " + from + " goes nowhere (silent)";
                const auto why = isDevice (col) ? juce::String() : refusal (song, h.row, col, false);
                return why.isNotEmpty() ? from + juce::String::fromUTF8 (" \xe2\x86\x92 ") + channelName (song, col) + ": " + why
                                        : "Click: " + from + " outputs to " + channelName (song, col);
            }
            const auto index = sendIndex (h.row, h.column);
            if (index >= 0)
                return from + juce::String::fromUTF8 (" \xe2\x86\x92 ") + channelName (song, h.column) + ": send "
                       + sendText (song.mixer[static_cast<size_t> (h.row)].sends[static_cast<size_t> (index)])
                       + " dB. Drag or scroll to change, double-click to type, right-click for more.";
            const auto why = refusal (song, h.row, h.column, true);
            return why.isNotEmpty() ? why : "Click: send " + from + " to " + channelName (song, h.column) + " at -6 dB";
        }

    private:
        static constexpr int rowHeaderWidth = 180, cell = 38, rowHeight = 30, headerHeight = 52, groupGap = 24;
        static constexpr int noneColumn = -1;

        struct Hit
        {
            int row = -1, column = -1;
            bool send = false;
        };

        [[nodiscard]] int outputX (int index) const { return rowHeaderWidth + index * cell; }
        [[nodiscard]] int sendX (int channel) const { return rowHeaderWidth + static_cast<int> (outputColumns.size()) * cell + groupGap + (channel - 1) * cell; }
        [[nodiscard]] static int rowY (int row) { return headerHeight + (row - 1) * rowHeight; }
        [[nodiscard]] static juce::Rectangle<int> cellBounds (int row, int x) { return { x, rowY (row), cell, rowHeight }; }

        [[nodiscard]] Hit hit (juce::Point<int> p) const
        {
            Hit h;
            if (p.y >= headerHeight)
                h.row = (p.y - headerHeight) / rowHeight + 1;
            if (h.row > rows)
                h.row = -1;
            if (p.x >= outputX (0) && p.x < outputX (static_cast<int> (outputColumns.size())))
                h.column = (p.x - outputX (0)) / cell;
            else if (p.x >= sendX (1) && p.x < sendX (rows + 1))
            {
                h.column = (p.x - sendX (1)) / cell + 1;
                h.send = true;
            }
            return h;
        }

        [[nodiscard]] int sendIndex (int row, int target) const
        {
            const auto& sends = studio.project().mixer[static_cast<size_t> (row)].sends;
            for (size_t i = 0; i < sends.size(); ++i)
                if (sends[i].target == target)
                    return static_cast<int> (i);
            return -1;
        }

        void paintOutputCell (juce::Graphics& g, int row, int index, const model::MixerChannel& m, const Hit& hover) const
        {
            const auto col = outputColumns[static_cast<size_t> (index)];
            const auto box = cellBounds (row, outputX (index)).toFloat();
            const bool current = col == noneColumn ? m.directOut < 0
                               : isDevice (col)    ? m.directOut == pairOf (col)
                                                   : m.directOut == 0 && m.output == col;
            const bool hovered = ! hover.send && hover.row == row && hover.column == index;
            if (col == row)
            {
                g.setColour (colour::hairline);
                g.drawLine (box.getX() + 8.0f, box.getBottom() - 8.0f, box.getRight() - 8.0f, box.getY() + 8.0f, 1.0f);
                return;
            }
            const auto dot = juce::Rectangle<float> (12.0f, 12.0f).withCentre (box.getCentre());
            if (current)
            {
                g.setColour (col == noneColumn ? colour::warning : colour::accent);
                g.fillEllipse (dot);
                return;
            }
            const bool valid = col == noneColumn || isDevice (col) || refusal (studio.project(), row, col, false).isEmpty();
            if (! valid)
                return;
            g.setColour (hovered ? colour::text : colour::lineStrong);
            g.drawEllipse (dot.reduced (hovered ? 0.5f : 2.0f), hovered ? 1.6f : 1.0f);
        }

        void paintSendCell (juce::Graphics& g, int row, int target, const model::MixerChannel& m, const Hit& hover) const
        {
            const auto box = cellBounds (row, sendX (target)).toFloat().reduced (3.0f, 4.0f);
            const bool hovered = hover.send && hover.row == row && hover.column == target;
            if (target == row)
            {
                g.setColour (colour::hairline);
                g.drawLine (box.getX() + 5.0f, box.getBottom() - 4.0f, box.getRight() - 5.0f, box.getY() + 4.0f, 1.0f);
                return;
            }
            for (const auto& s : m.sends)
                if (s.target == target)
                {
                    g.setColour (s.muted ? colour::control : colour::accentSoft);
                    g.fillRoundedRectangle (box, size::radiusSmall);
                    if (hovered)
                    {
                        g.setColour (colour::accent);
                        g.drawRoundedRectangle (box.reduced (0.5f), size::radiusSmall, 1.0f);
                    }
                    g.setColour (s.muted ? colour::textFaint : colour::text);
                    g.setFont (monoFont (type::caption));
                    g.drawText (gainToDbText (s.level), box, juce::Justification::centred, false);
                    return;
                }
            if (hovered && refusal (studio.project(), row, target, true).isEmpty())
            {
                g.setColour (colour::textDim);
                g.drawRoundedRectangle (box.reduced (0.5f), size::radiusSmall, 1.0f);
                g.setFont (font (type::label, Weight::medium));
                g.drawText ("+", box, juce::Justification::centred, false);
            }
        }

        Studio& studio;
        LevelTyper typer;
        std::vector<int> outputColumns;
        int rows = 0;
        bool dragging = false, moved = false;
        int dragRow = -1, dragIndex = -1;
        float dragStartLevel = 0.0f;
        model::Project dragBefore;
        juce::uint32 lastWheel = 0;
        int wheelCell = -1;
    };

    // =================================================================================
    RoutingView::RoutingView (Studio& s) : studio (s)
    {
        graph = std::make_unique<Graph> (*this);
        matrix = std::make_unique<Matrix> (*this);
        addAndMakeVisible (*graph);
        matrixViewport.setViewedComponent (matrix.get(), false);
        matrixViewport.setScrollBarThickness (10);
        addChildComponent (matrixViewport);

        modeSwitch.onChange = [this] (int index) { setMatrixMode (index == 1); };
        addAndMakeVisible (modeSwitch);

        for (auto* b : { &layoutButton, &fitButton, &busButton })
        {
            b->setFlat (true);
            addAndMakeVisible (*b);
        }
        layoutButton.setLabel ("Arrange");
        fitButton.setLabel ("Fit");
        busButton.setLabel ("Bus");
        layoutButton.onClick = [this] { autoLayout(); };
        fitButton.onClick = [this] { graph->fit(); };
        busButton.onClick = [this]
        {
            juce::PopupMenu menu;
            addNewBusItems (menu, studio, nullptr);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&busButton));
        };

        studio.addListener (this);
        startTimerHz (24);
    }

    RoutingView::~RoutingView()
    {
        studio.removeListener (this);
    }

    void RoutingView::setMatrixMode (bool on)
    {
        modeSwitch.setSelected (on ? 1 : 0);
        graph->setVisible (! on);
        matrixViewport.setVisible (on);
        layoutButton.setVisible (! on);
        fitButton.setVisible (! on);
        if (on)
            matrix->refresh();
        else
            graph->refresh();
    }

    void RoutingView::autoLayout()
    {
        auto before = studio.project();
        bool any = false;
        for (auto& m : studio.project().mixer)
        {
            any = any || m.graphX >= 0.0f;
            m.graphX = m.graphY = -1.0f;
        }
        if (any)
        {
            studio.checkpointFrom (std::move (before));
            studio.changed();
        }
        graph->fit();
    }

    void RoutingView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
    }

    void RoutingView::resized()
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidthFor (getWidth()) + 28);
        busButton.setBounds (bar.removeFromRight (64));
        bar.removeFromRight (space::xs);
        fitButton.setBounds (bar.removeFromRight (56));
        bar.removeFromRight (space::xs);
        layoutButton.setBounds (bar.removeFromRight (90));
        bar.removeFromRight (space::sm);
        modeSwitch.setBounds (bar.removeFromRight (196));
        graph->setBounds (r);
        matrixViewport.setBounds (r);
        matrix->refresh();
    }

    void RoutingView::visibilityChanged()
    {
        if (isShowing())
            projectChanged();
    }

    void RoutingView::projectChanged()
    {
        if (! isShowing())
            return;
        if (graph->isVisible())
            graph->refresh();
        else
            matrix->refresh();
    }

    void RoutingView::timerCallback()
    {
        if (! isShowing())
            return;
        if (graph->isVisible())
            graph->updateMeters();
        else
            matrix->repaint();
    }
}
