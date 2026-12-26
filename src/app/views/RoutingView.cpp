#include "RoutingView.h"
#include "../ui/InstrumentIcons.h"
#include "FloatingStrip.h"
#include "RoutingFlow.h"
#include "RoutingLanes.h"

#include <ms/dsp/Effects.h>
#include <ms/model/AutomationClips.h>
#include <ms/model/Routing.h>
#include <ms/model/RoutingLayout.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <sstream>
#include <utility>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int deviceNode = 1000;               ///< node id of device output pair k = deviceNode + k
        constexpr float maxSendGain = model::Send::maxLevel;
        constexpr float nodeWidth = 168.0f, nodeHeight = 62.0f;
        constexpr float columnGap = 224.0f, rowGap = 82.0f, margin = 48.0f;
        constexpr float rackPad = 14.0f, rackHeaderH = 26.0f;
        constexpr float groupPad = 14.0f, groupHeaderH = 26.0f;
        constexpr float collapsedGroupW = 196.0f, collapsedGroupH = 62.0f;
        constexpr float minGraphZoom = 0.15f, maxGraphZoom = 2.0f;

        bool isDevice (int node) noexcept { return node >= deviceNode; }
        int pairOf (int node) noexcept { return node - deviceNode; }
        bool isDestination (int node) noexcept { return node == 0 || isDevice (node); }

        juce::String unicodeMinus() { return juce::String::fromUTF8 ("\xe2\x88\x92"); }
        juce::String unicodeNegInf() { return juce::String::fromUTF8 ("\xe2\x88\x92\xe2\x88\x9e"); }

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

        /** Compact, truthful dB formatting for SendLevelBadge (LV-01 / LV-03):
            - Exact zero (<= 0.0f) renders as Unicode "−∞".
            - Tiny positive levels (> 0.0f) always show an honest finite dB value, never "−∞". */
        juce::String formatSendDbCompact (float gain)
        {
            if (gain <= 0.0f || ! std::isfinite (gain))
                return unicodeNegInf();
            const float db = juce::Decibels::gainToDecibels (gain, -96.0f);
            if (std::abs (db) < 0.05f)
                return "0.0";
            if (db > 0.0f)
                return "+" + juce::String (db, 1);
            return unicodeMinus() + juce::String (std::abs (db), 1);
        }

        juce::String formatSendBadgeText (const model::Send& s, bool automated)
        {
            juce::String t;
            if (s.muted)    t << "M ";
            if (automated)  t << "A ";
            if (s.preFader) t << "P ";
            if (s.inverted) t << juce::String::fromUTF8 ("\xc3\x98 ");
            t << formatSendDbCompact (s.level);
            return t;
        }

        juce::String formatSendTooltip (const model::Project& song, int from, const model::Send& s, bool automated)
        {
            juce::String t = channelName (song, from) + juce::String::fromUTF8 (" \xe2\x86\x92 ") + channelName (song, s.target) + ": ";
            if (s.muted)
                t << "Muted (stored " << formatSendDbCompact (s.level) << " dB)";
            else if (automated)
                t << "Automated send (base " << formatSendDbCompact (s.level) << " dB)";
            else if (s.level <= 0.0f)
                t << "Send level at minimum (" << unicodeNegInf() << " dB)";
            else
                t << formatSendDbCompact (s.level) << " dB";
            if (s.preFader) t << " · Pre-fader";
            if (s.inverted) t << " · Polarity inverted";
            t << ". Scroll or drag to adjust, double-click to type, right-click for options.";
            return t;
        }

        float stepDb (float gain, float db) noexcept
        {
            if (gain <= 0.0f)
            {
                if (db <= 0.0f)
                    return 0.0f;
                const float next = -60.0f + db;
                return std::min (maxSendGain, juce::Decibels::decibelsToGain (next));
            }
            const float now = juce::Decibels::gainToDecibels (gain, -60.0f);
            const float next = now + db;
            return next <= -60.0f ? 0.0f : std::min (maxSendGain, juce::Decibels::decibelsToGain (next));
        }

        /** Runs an audio/routing structural edit on the song. One undo step when it succeeds. */
        bool apply (Studio& studio, const std::function<bool (model::Project&)>& edit, const juce::String& refused = {})
        {
            auto before = studio.project();
            if (! edit (studio.project()))
            {
                studio.project() = std::move (before);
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

        /** Why a channel cannot output to (or send to) a node, or empty when it can.
            Uses optional O(1) RoutingReachability when provided (zero Project copies!). */
        juce::String refusalFast (const model::Project& p, int from, int to, bool send, const model::RoutingReachability* reach)
        {
            if (from == to)
                return "A channel cannot feed itself";
            if (from <= 0 || from >= static_cast<int> (p.mixer.size()))
                return "Invalid source channel";
            if (send)
            {
                if (to == 0 || isDevice (to))
                    return "Sends go to a bus, not to an output";
                const auto& m = p.mixer[static_cast<size_t> (from)];
                for (const auto& s : m.sends)
                    if (s.target == to)
                        return "Already sent there";
                if (m.sends.size() >= static_cast<size_t> (model::MixerChannel::maxSends))
                    return "This channel has all " + juce::String (model::MixerChannel::maxSends) + " sends in use";
                const bool ok = reach != nullptr ? reach->canSendTo (p, from, to) : model::routing::canSendTo (p, from, to);
                return ok ? juce::String() : juce::String ("That would make a loop");
            }
            if (isDevice (to))
                return {};
            const bool ok = reach != nullptr ? reach->canOutputTo (from, to) : model::routing::canOutputTo (p, from, to);
            return ok ? juce::String() : juce::String ("That would make a loop");
        }

        /** Effects on a channel that can be keyed: built-in compressors/gates and plugins with sidechain input. */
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

        std::set<std::pair<int, int>> findAutomatedSends (const model::Project& song)
        {
            std::set<std::pair<int, int>> out;
            const auto n = static_cast<int> (song.mixer.size());
            for (const auto& l : song.automation)
                if (l.enabled && ! l.points.empty() && l.target == model::AutomationTarget::sendLevel
                    && l.channel > 0 && l.channel < n && l.sendTarget > 0 && l.sendTarget < n)
                    out.insert ({ l.channel, l.sendTarget });
            for (const auto& ac : song.automationClips)
                if (! ac.points.empty() && ac.target == model::AutomationTarget::sendLevel
                    && ac.channel > 0 && ac.channel < n && ac.sendTarget > 0 && ac.sendTarget < n)
                    out.insert ({ ac.channel, ac.sendTarget });
            return out;
        }

        juce::PopupMenu sendMenu (Studio& studio, int channel, int index)
        {
            juce::PopupMenu menu;
            const auto& mixer = studio.project().mixer;
            if (channel <= 0 || channel >= static_cast<int> (mixer.size())
                || index < 0 || index >= static_cast<int> (mixer[static_cast<size_t> (channel)].sends.size()))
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
            menu.addItem ("Level minimum (" + unicodeNegInf() + " dB)", set ([] (model::Send& s) { s.level = 0.0f; }));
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

        void addNewBusItems (juce::PopupMenu& menu, Studio& studio, std::function<bool (model::Project&, int bus)> then,
                             std::optional<juce::Point<float>> worldPos = std::nullopt)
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
                        model::ensureRoutingLayoutKeys (p);
                        if (worldPos.has_value())
                        {
                            auto& mc = p.mixer[static_cast<size_t> (bus)];
                            mc.routingLayout.placed = true;
                            mc.routingLayout.x = std::round (worldPos->x);
                            mc.routingLayout.y = std::round (worldPos->y);
                            mc.routingLayout.manualPin = true;
                            mc.graphX = mc.routingLayout.x >= 0.0f ? mc.routingLayout.x : -1.0f;
                            mc.graphY = mc.routingLayout.y >= 0.0f ? mc.routingLayout.y : -1.0f;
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

            [[nodiscard]] bool isOpen() const noexcept { return box.isVisible(); }

            void open (juce::Rectangle<int> where, float gain, std::function<void (float)> done)
            {
                onDone = std::move (done);
                box.setBounds (where.withSizeKeepingCentre (std::max (where.getWidth(), 64), std::max (where.getHeight(), 22)));
                box.setText (gain <= 0.0f ? juce::String ("-60") : juce::String (juce::Decibels::gainToDecibels (gain, -60.0f), 1), false);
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
                if (index < 0 || index >= static_cast<int> (sends.size())) return false;
                sends[static_cast<size_t> (index)].level = gain;
                return true;
            });
        }

        float meterPosition (float gain) noexcept
        {
            if (gain <= 0.00001f)
                return 0.0f;
            return juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (gain) + 60.0f) / 66.0f);
        }

        juce::Colour meterColour (float gain) noexcept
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

        void markTopologyDirty()
        {
            topologyDirty = true;
            geometryDirty = true;
        }

        void markGeometryDirty()
        {
            geometryDirty = true;
        }

        void refresh()
        {
            ensureSyncedToSongCamera();
            topologyDirty = true;
            geometryDirty = true;
            ensureCache();
            repaint();
        }

        void refreshLayoutOnly()
        {
            // Visual-only update (layout move, group toggle, live send level): rebuild cache without clobbering camera.
            topologyDirty = true;
            geometryDirty = true;
            ensureCache();
            repaint();
        }

        void fitAll()
        {
            ensureCache();
            if (nodes.empty() && visualGroups.empty())
                return;
            juce::Rectangle<float> box;
            bool have = false;
            for (const auto& n : nodes)
            {
                if (n.hiddenByGroup) continue;
                box = have ? box.getUnion (n.world) : n.world;
                have = true;
            }
            for (const auto& g : visualGroups)
            {
                if (! g.world.isEmpty())
                {
                    box = have ? box.getUnion (g.world) : g.world;
                    have = true;
                }
            }
            if (hasRackFrame && ! rackWorld.isEmpty())
                box = have ? box.getUnion (rackWorld) : rackWorld, have = true;
            if (have)
                fitWorldRect (box);
        }

        void fitSelection()
        {
            ensureCache();
            juce::Rectangle<float> box;
            bool have = false;
            for (const auto id : selection)
                if (const auto* n = findNode (id); n != nullptr && ! n->hiddenByGroup)
                {
                    box = have ? box.getUnion (n->world) : n->world;
                    have = true;
                }
            if (have)
                fitWorldRect (box);
            else
                fitAll();
        }

        void fitGroup (const std::string& groupId)
        {
            ensureCache();
            for (const auto& g : visualGroups)
                if (g.id == groupId && ! g.world.isEmpty())
                {
                    fitWorldRect (g.world);
                    return;
                }
        }

        [[nodiscard]] float currentZoom() const noexcept { return zoom; }

        void updateMeters()
        {
            if (nodes.empty())
                ensureCache();
            const auto n = static_cast<int> (studio.project().mixer.size());
            levels.resize (static_cast<size_t> (n), 0.0f);
            for (int c = 0; c < n; ++c)
            {
                const auto r = studio.readChannelPeak (c);
                const auto now = std::max (r.left, r.right);
                auto& held = levels[static_cast<size_t> (c)];
                const auto next = std::max (now, held * 0.85f);
                const auto clamped = next < 0.0005f ? 0.0f : next;
                if (std::abs (clamped - held) > 0.002f)
                {
                    held = clamped;
                    if (const auto* node = findNode (c); node != nullptr && ! node->hiddenByGroup)
                    {
                        const auto sr = toScreen (node->world);
                        auto bar = sr.reduced (8.0f * zoom, 0.0f).removeFromBottom (8.0f * zoom).expanded (2.0f);
                        repaint (bar.toNearestInt());
                    }
                }
            }
        }

        void resized() override
        {
            ensureSyncedToSongCamera();
            if (! fitted && getWidth() > 0 && getHeight() > 0)
            {
                fitted = true;
                const auto& rv = studio.project().routingView;
                if (rv.hasSavedCamera && std::isfinite (rv.zoom) && std::isfinite (rv.centerX) && std::isfinite (rv.centerY))
                    applySavedCamera (rv);
                else
                    fitAll();
            }
            else if (getWidth() > 0 && getHeight() > 0)
            {
                geometryDirty = true;
            }
        }

        // ------------------------------------------------------------------ inspection & QA helpers
        [[nodiscard]] int visibleSendBadgeCount() const
        {
            const_cast<Graph*> (this)->ensureCache();
            int count = 0;
            for (const auto& cb : cables)
                if (cb.kind == CableKind::send && cb.badgeVisible)
                    ++count;
            return count;
        }

        [[nodiscard]] juce::Rectangle<float> sendBadgeBounds (int fromChannel, int toChannel) const
        {
            const_cast<Graph*> (this)->ensureCache();
            for (const auto& cb : cables)
                if (cb.kind == CableKind::send && cb.from == fromChannel && cb.to == toChannel && cb.badgeVisible)
                    return cb.label;
            return {};
        }

        [[nodiscard]] juce::Rectangle<float> nodeScreenBounds (int nodeId) const
        {
            const_cast<Graph*> (this)->ensureCache();
            if (const auto* n = findNode (nodeId))
                return n->hiddenByGroup ? juce::Rectangle<float>() : toScreen (n->world);
            return {};
        }

        [[nodiscard]] juce::Point<float> nodeWorldPosition (int nodeId) const
        {
            const_cast<Graph*> (this)->ensureCache();
            if (const auto* n = findNode (nodeId))
                return n->world.getPosition();
            return {};
        }

        [[nodiscard]] juce::Rectangle<float> outputRackHeaderBounds() const
        {
            const_cast<Graph*> (this)->ensureCache();
            return hasRackFrame ? toScreen (rackHeaderWorld) : juce::Rectangle<float>();
        }

        void setSelectedNodesForTest (const std::vector<int>& ids)
        {
            ensureCache();
            selection = ids;
            geometryDirty = true;
            ensureCache();
            repaint();
        }

        void dispatchWheelAt (juce::Point<float> pos, float deltaY, float deltaX, juce::ModifierKeys mods)
        {
            ensureCache();
            juce::MouseWheelDetails w {};
            w.deltaX = deltaX;
            w.deltaY = deltaY;
            w.isReversed = false;
            w.isSmooth = false;
            w.isInertial = false;
            handleWheelAt (pos, w, mods);
        }

        void startAndCommitNodeMove (int nodeId, juce::Point<float> worldDelta)
        {
            ensureCache();
            if (auto* n = findNode (nodeId))
            {
                moveStart.clear();
                moveStart[nodeId] = n->world.getPosition();
                n->world.setPosition (n->world.getPosition() + worldDelta);
                commitMove (false, {});
            }
        }

        void startAndCommitRackMove (juce::Point<float> worldDelta)
        {
            ensureCache();
            moveStart.clear();
            for (const auto& n : nodes)
                if (isDestination (n.id) && isDestinationAttached (n.id) && ! isNodeLocked (n.id))
                    moveStart[n.id] = n.world.getPosition();
            for (auto& [id, start] : moveStart)
                if (auto* n = findNode (id))
                    n->world.setPosition (start + worldDelta);
            commitMove (true, "Move Output Rack");
        }

        void simulateSendDrag (int fromChannel, int toChannel, float newLevel, bool finish)
        {
            ensureCache();
            auto before = studio.project();
            studio.setLiveSendLevel (fromChannel, toChannel, newLevel);
            if (finish)
                studio.checkpointFrom (std::move (before));
        }

        bool createVisualGroupFromSelection (const juce::String& requestedName)
        {
            ensureCache();
            const auto channels = selectedChannels();
            if (channels.empty())
                return false;
            auto before = studio.project();
            auto& song = studio.project();
            model::ensureRoutingLayoutKeys (song);

            model::RoutingVisualGroup g;
            g.id = "vg_" + std::to_string (song.newId());
            g.name = requestedName.trim().isNotEmpty()
                         ? requestedName.trim().toStdString()
                         : ("Visual Group " + std::to_string (song.routingView.groups.size() + 1));
            g.isAutoFamily = false;
            float sumX = 0.0f, sumY = 0.0f;
            int cnt = 0;
            for (const auto c : channels)
            {
                auto& mc = song.mixer[static_cast<size_t> (c)];
                // Remove from any previous manual group first
                for (auto& existing : song.routingView.groups)
                    existing.memberKeys.erase (std::remove (existing.memberKeys.begin(), existing.memberKeys.end(), mc.routingLayout.layoutKey),
                                               existing.memberKeys.end());
                mc.routingLayout.visualGroupId = g.id;
                g.memberKeys.push_back (mc.routingLayout.layoutKey);
                if (const auto* n = findNode (c))
                {
                    if (! mc.routingLayout.placed)
                    {
                        mc.routingLayout.placed = true;
                        mc.routingLayout.x = std::round (n->world.getX());
                        mc.routingLayout.y = std::round (n->world.getY());
                        mc.graphX = mc.routingLayout.x >= 0.0f ? mc.routingLayout.x : -1.0f;
                        mc.graphY = mc.routingLayout.y >= 0.0f ? mc.routingLayout.y : -1.0f;
                    }
                    sumX += n->world.getX();
                    sumY += n->world.getY();
                    ++cnt;
                }
            }
            if (cnt > 0)
            {
                g.x = std::round (sumX / static_cast<float> (cnt));
                g.y = std::round (sumY / static_cast<float> (cnt));
            }
            // Drop any manual groups that became empty
            song.routingView.groups.erase (
                std::remove_if (song.routingView.groups.begin(), song.routingView.groups.end(),
                                [] (const model::RoutingVisualGroup& grp) { return ! grp.isAutoFamily && grp.memberKeys.empty(); }),
                song.routingView.groups.end());
            song.routingView.groups.push_back (std::move (g));
            studio.commitRoutingLayout (std::move (before), "Create visual group");
            return true;
        }

        bool toggleVisualGroupCollapsed (const std::string& groupId)
        {
            auto before = studio.project();
            auto& groups = studio.project().routingView.groups;
            for (auto& g : groups)
                if (g.id == groupId)
                {
                    g.collapsed = ! g.collapsed;
                    studio.commitRoutingLayout (std::move (before), g.collapsed ? "Collapse visual group" : "Expand visual group");
                    return true;
                }
            return false;
        }

        bool collapseAllVisualGroups (bool collapsed)
        {
            auto before = studio.project();
            bool any = false;
            for (auto& g : studio.project().routingView.groups)
                if (g.collapsed != collapsed)
                {
                    g.collapsed = collapsed;
                    any = true;
                }
            if (! any)
                return false;
            studio.commitRoutingLayout (std::move (before), collapsed ? "Collapse visual groups" : "Expand visual groups");
            return true;
        }

        void arrangeUnlocked (bool respectManualPins)
        {
            auto before = studio.project();
            auto& song = studio.project();
            model::ensureRoutingLayoutKeys (song);

            // If respecting manual pins, temporarily mark manual-pinned nodes as locked during arrange
            std::vector<std::pair<size_t, bool>> tempLocked;
            if (respectManualPins)
                for (size_t c = 0; c < song.mixer.size(); ++c)
                    if (song.mixer[c].routingLayout.manualPin && ! song.mixer[c].routingLayout.locked)
                    {
                        tempLocked.emplace_back (c, false);
                        song.mixer[c].routingLayout.locked = true;
                    }

            model::ArrangeOptions opts;
            opts.viewportWidth = std::max (900.0f, static_cast<float> (std::max (getWidth(), 1200)) / std::max (0.65f, zoom));
            opts.viewportHeight = std::max (480.0f, static_cast<float> (std::max (getHeight(), 600)) / std::max (0.65f, zoom));
            opts.nodeWidth = nodeWidth;
            opts.nodeHeight = nodeHeight;
            opts.columnGap = columnGap;
            opts.rowGap = rowGap;
            opts.margin = margin;
            opts.respectLocks = true;
            opts.groupByRole = song.routingView.groupByRole;
            opts.devicePairs = devicePairs (studio);

            const auto res = model::arrangeRoutingLayout (song, opts);

            for (const auto& [idx, wasLocked] : tempLocked)
                if (idx < song.mixer.size())
                    song.mixer[idx].routingLayout.locked = wasLocked;

            studio.commitRoutingLayout (std::move (before), respectManualPins ? "Arrange unlocked routing nodes" : "Arrange routing layout");
            if (res.preservedLocks > 0)
                studio.setMessage ("Arranged " + juce::String (res.arrangedNodes) + " nodes (" + juce::String (res.preservedLocks) + " locked kept in place)");
            fitAll();
        }

        void tidyLeftToRight()
        {
            auto before = studio.project();
            flow::Options o { { static_cast<float> (getWidth()), static_cast<float> (getHeight()) }, { nodeWidth, nodeHeight }, devicePairs (studio), {} };
            for (const auto& vg : visualGroups)
                if (vg.collapsed) o.obstacles.push_back (vg.world);
            const auto locked = flow::tidy (studio.project(), o);
            studio.commitRoutingLayout (std::move (before), "Tidy routing left to right");
            fitAll();
            studio.setMessage (locked > 0 ? "Tidied left to right (" + juce::String (locked) + " locked kept in place)" : juce::String ("Tidied left to right"));
        }

        // ------------------------------------------------------------------ painting
        void paint (juce::Graphics& g) override
        {
            ensureCache();

            g.fillAll (colour::canvas);
            paintGrid (g);

            // 1. Background role-family frames (visual only, non-destructive)
            for (const auto& rf : roleFrames)
                paintRoleFrame (g, rf);

            // 2. Expanded manual visual group frames
            for (const auto& vg : visualGroups)
                if (! vg.collapsed)
                    paintVisualGroupFrame (g, vg);

            // 3. Outputs Rack background container
            if (hasRackFrame)
                paintOutputRackFrame (g);

            // 4. Cables (using cached Bezier & pre-dashed Paths — zero per-frame allocations!)
            for (size_t i = 0; i < cables.size(); ++i)
                paintCable (g, cables[i], static_cast<int> (i) == selectedCable || static_cast<int> (i) == hoverCable);

            // 5. Visible nodes (cards sit above cables)
            for (const auto& n : nodes)
                if (! n.hiddenByGroup)
                    paintNode (g, n);

            // 6. Collapsed visual group summary cards
            for (const auto& vg : visualGroups)
                if (vg.collapsed)
                    paintCollapsedGroupCard (g, vg);

            // 7. Exposed SendLevelBadges (only visible badges paint & receive hit tests)
            for (size_t i = 0; i < cables.size(); ++i)
                if (cables[i].kind == CableKind::send && cables[i].badgeVisible)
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
            if (studio.project().mixer.size() <= 1)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::body));
                g.drawText ("No mixer channels yet. Right-click to add a bus.", getLocalBounds(), juce::Justification::centred);
            }
        }

        juce::String getTooltip() override
        {
            ensureCache();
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
            {
                const auto& cb = cables[static_cast<size_t> (l)];
                const auto& song = studio.project();
                if (cb.from > 0 && cb.from < static_cast<int> (song.mixer.size())
                    && cb.sendIndex >= 0 && cb.sendIndex < static_cast<int> (song.mixer[static_cast<size_t> (cb.from)].sends.size()))
                {
                    const auto& s = song.mixer[static_cast<size_t> (cb.from)].sends[static_cast<size_t> (cb.sendIndex)];
                    return formatSendTooltip (song, cb.from, s, cb.automated);
                }
            }
            if (const auto n = nodeAt (pos); n >= 0)
            {
                if (isDevice (n))
                    return "Hardware output " + channelName (studio.project(), n) + ". Drag to detach/move; right-click for Rack/Lock options.";
                return n == 0
                    ? "Master output. Drag to detach/move; double-click for strip; right-click for Rack/Lock options."
                    : "Drag to move. Double-click for strip; right-click for routing, Lock, or Visual Group options.";
            }
            if (const auto gi = groupHeaderAt (pos); gi >= 0)
                return "Visual group \"" + juce::String::fromUTF8 (visualGroups[static_cast<size_t> (gi)].name.c_str())
                       + "\": drag header to move, click chevron or double-click to fold/unfold, right-click for options.";
            if (rackHeaderAt (pos))
                return "Outputs Rack: drag header to move attached outputs together; right-click to lock or reattach all.";
            if (const auto c = cableAt (pos); c >= 0)
                return "Drag to re-plug, right-click for options, Delete to unplug";
            return {};
        }

        // ------------------------------------------------------------------ mouse
        void mouseMove (const juce::MouseEvent& e) override
        {
            ensureCache();
            const auto pos = e.position;
            const auto jack = jackAt (pos);
            const bool onJack = jack.node >= 0 && jack.kind != JackKind::in;
            const auto label = onJack ? -1 : labelAt (pos);
            const auto node = onJack || label >= 0 ? -1 : nodeAt (pos);
            const auto groupHdr = onJack || label >= 0 || node >= 0 ? -1 : groupHeaderAt (pos);
            const bool rackHdr = ! onJack && label < 0 && node < 0 && groupHdr < 0 && rackHeaderAt (pos);
            const auto cable = onJack || label >= 0 || node >= 0 || groupHdr >= 0 || rackHdr ? -1 : cableAt (pos);

            const bool focusChanged = (label != hoverLabel || cable != hoverCable || node != hoverNode);
            if (focusChanged)
            {
                hoverLabel = label;
                hoverCable = cable;
                hoverNode = node;
                if (studio.project().routingView.labelMode != model::RoutingLabelMode::always)
                    updateBadgeVisibilityAndPlacement();
                repaint();
            }
            setMouseCursor (onJack                                       ? juce::MouseCursor::CrosshairCursor
                            : label >= 0                                 ? juce::MouseCursor::UpDownResizeCursor
                            : (groupHdr >= 0 || rackHdr)                 ? juce::MouseCursor::DraggingHandCursor
                            : cable >= 0                                 ? juce::MouseCursor::PointingHandCursor
                                                                         : juce::MouseCursor::NormalCursor);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverLabel != -1 || hoverCable != -1 || hoverNode != -1)
            {
                hoverLabel = hoverCable = hoverNode = -1;
                if (studio.project().routingView.labelMode != model::RoutingLabelMode::always)
                    updateBadgeVisibilityAndPlacement();
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            ensureCache();
            grabKeyboardFocus();
            const auto pos = e.position;
            downPos = pos;
            mode = Mode::none;
            dragged = false;
            draggingRack = false;
            dragGroupId.clear();

            if (e.mods.isMiddleButtonDown() || (e.mods.isAltDown() && ! e.mods.isPopupMenu()))
            {
                mode = Mode::pan;
                panStart = pan;
                return;
            }

            if (e.mods.isPopupMenu())
            {
                // Strict paint-order right-click priority
                if (const auto l = labelAt (pos); l >= 0)
                    showMenu (sendMenu (studio, cables[static_cast<size_t> (l)].from, cables[static_cast<size_t> (l)].sendIndex));
                else if (const auto n = nodeAt (pos); n >= 0)
                {
                    if (std::find (selection.begin(), selection.end(), n) == selection.end())
                        selection = { n };
                    repaint();
                    showNodeMenu (n);
                }
                else if (const auto gi = groupHeaderAt (pos); gi >= 0)
                    showVisualGroupMenu (visualGroups[static_cast<size_t> (gi)].id);
                else if (rackHeaderAt (pos))
                    showRackMenu();
                else if (const auto c = cableAt (pos); c >= 0)
                    showCableMenu (c);
                else
                    showCanvasMenu (pos);
                return;
            }

            // 1. Jacks win over everything
            if (const auto jack = jackAt (pos); jack.node >= 0 && jack.kind != JackKind::in)
            {
                mode = Mode::patch;
                patchFrom = jack.node;
                patchKind = jack.kind == JackKind::out ? CableKind::output : jack.kind == JackKind::send ? CableKind::send : CableKind::key;
                activeCable = -1;
                patchStart = jackPoint (jack.node, jack.kind);
                return;
            }

            // 2. Exposed SendLevelBadge
            if (const auto l = labelAt (pos); l >= 0)
            {
                mode = Mode::level;
                activeCable = l;
                levelBefore = studio.project();
                const auto& cb = cables[static_cast<size_t> (l)];
                levelStart = studio.project().mixer[static_cast<size_t> (cb.from)].sends[static_cast<size_t> (cb.sendIndex)].level;
                return;
            }

            // 3. Node card bodies (win over cables passing behind cards!)
            if (const auto n = nodeAt (pos); n >= 0)
            {
                selectedCable = -1;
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
                    if (const auto* node = findNode (s); node != nullptr && ! node->hiddenByGroup && ! isNodeLocked (s))
                        moveStart[s] = node->world.getPosition();
                if (studio.project().routingView.labelMode != model::RoutingLabelMode::always)
                    updateBadgeVisibilityAndPlacement();
                repaint();
                return;
            }

            // 4. Visual group headers & collapse chevrons
            if (const auto gi = groupHeaderAt (pos); gi >= 0)
            {
                selectedCable = -1;
                const auto& vg = visualGroups[static_cast<size_t> (gi)];
                if (vg.chevronScreen.expanded (4.0f).contains (pos))
                {
                    toggleVisualGroupCollapsed (vg.id);
                    return;
                }
                if (! vg.locked)
                {
                    mode = Mode::moveGroup;
                    dragGroupId = vg.id;
                    dragGroupStart = { vg.world.getX(), vg.world.getY() };
                    moveStart.clear();
                    for (const auto ch : vg.memberChannels)
                        if (const auto* node = findNode (ch); node != nullptr && ! isNodeLocked (ch))
                            moveStart[ch] = node->world.getPosition();
                }
                return;
            }

            // 5. Outputs Rack header
            if (rackHeaderAt (pos))
            {
                selectedCable = -1;
                if (! studio.project().routingView.rackLocked)
                {
                    mode = Mode::moveRack;
                    draggingRack = true;
                    moveStart.clear();
                    for (const auto& n : nodes)
                        if (isDestination (n.id) && isDestinationAttached (n.id) && ! isNodeLocked (n.id))
                            moveStart[n.id] = n.world.getPosition();
                }
                return;
            }

            // 6. Cable paths
            if (const auto c = cableAt (pos); c >= 0)
            {
                selectedCable = c;
                selection.clear();
                mode = Mode::cablePending;
                activeCable = c;
                if (studio.project().routingView.labelMode != model::RoutingLabelMode::always)
                    updateBadgeVisibilityAndPlacement();
                repaint();
                return;
            }
            selectedCable = -1;

            // 7. Empty canvas -> marquee box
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
                    geometryDirty = true;
                    break;
                case Mode::level:
                {
                    if (activeCable >= 0 && activeCable < static_cast<int> (cables.size()))
                    {
                        const auto cb = cables[static_cast<size_t> (activeCable)];
                        const auto steps = (downPos.y - pos.y) / 4.0f * (e.mods.isShiftDown() ? 0.1f : 0.5f);
                        const float nextGain = stepDb (levelStart, steps);
                        studio.setLiveSendLevel (cb.from, cb.to, nextGain);
                    }
                    break;
                }
                case Mode::cablePending:
                {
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
                case Mode::moveRack:
                case Mode::moveGroup:
                {
                    const auto delta = (pos - downPos) / zoom;
                    for (auto& [id, start] : moveStart)
                        if (auto* node = findNode (id))
                            node->world.setPosition (start + delta);
                    if (mode == Mode::moveGroup)
                        for (auto& vg : visualGroups)
                            if (vg.id == dragGroupId)
                                vg.world.setPosition (dragGroupStart + delta);
                    recomputeGroupAndRackFrames();
                    geometryDirty = true;
                    break;
                }
                case Mode::box:
                {
                    boxEnd = pos;
                    selection.clear();
                    for (const auto& n : nodes)
                        if (! n.hiddenByGroup && toScreen (n.world).intersects (boxRect()))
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

            if (finished == Mode::pan && dragged)
                persistCameraState();
            else if (finished == Mode::level && dragged)
                studio.checkpointFrom (std::move (levelBefore));
            else if (finished == Mode::moveNodes && dragged)
                commitMove (false, "Move routing nodes");
            else if (finished == Mode::moveRack && dragged)
                commitMove (true, "Move Output Rack");
            else if (finished == Mode::moveGroup && dragged)
                commitGroupMove();
            else if ((finished == Mode::patch || finished == Mode::replug) && dragged)
                dropPatch (finished == Mode::replug, pos);

            hoverTarget = -1;
            draggingRack = false;
            dragGroupId.clear();
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            ensureCache();
            const auto pos = e.position;
            if (const auto l = labelAt (pos); l >= 0)
            {
                const auto cb = cables[static_cast<size_t> (l)];
                const auto& s = studio.project().mixer[static_cast<size_t> (cb.from)].sends[static_cast<size_t> (cb.sendIndex)];
                typer.open (cb.label.toNearestInt(), s.level, [this, cb] (float gain) { setSendLevel (studio, cb.from, cb.sendIndex, gain); });
                return;
            }
            if (const auto n = nodeAt (pos); n >= 0 && ! isDevice (n))
            {
                FloatingStrip::show (studio, n);
                return;
            }
            if (const auto gi = groupHeaderAt (pos); gi >= 0)
            {
                toggleVisualGroupCollapsed (visualGroups[static_cast<size_t> (gi)].id);
                return;
            }
            if (cableAt (pos) < 0 && ! rackHeaderAt (pos))
                showCanvasMenu (pos);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            ensureCache();
            handleWheelAt (e.position, w, e.mods);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (studio.typingKey (key))
                return true;

            if (const auto action = studio.keyAction (keys::Scope::routing, key))
            {
                switch (*action)
                {
                    case keys::Action::routingMaximize:
                        if (owner.onToggleMaximize)
                            owner.onToggleMaximize (! owner.isMaximized());
                        return true;
                    case keys::Action::routingArrange:
                        arrangeUnlocked (false);
                        return true;
                    case keys::Action::routingFitAll:
                        fitAll();
                        return true;
                    case keys::Action::routingCreateVisualGroup:
                        promptCreateVisualGroup();
                        return true;
                    default:
                        break;
                }
            }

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
                    if (! n.hiddenByGroup && n.id > 0 && ! isDevice (n.id))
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
        enum class Mode { none, pan, level, cablePending, patch, replug, moveNodes, moveRack, moveGroup, box };
        enum class CableKind { output, send, key };
        enum class JackKind { in, out, send, key };

        struct Node
        {
            int id = 0;
            juce::Rectangle<float> world;
            bool hiddenByGroup = false;
            std::string collapsedGroupId;
        };

        struct Cable
        {
            CableKind kind = CableKind::output;
            int from = 0, to = 0, sendIndex = -1;
            model::Id effect = model::invalidId;
            juce::Path path;                     ///< screen coordinates
            juce::Path dashedPath;               ///< precomputed dashed/dotted stroke (zero paint-time allocations)
            juce::Rectangle<float> bounds;       ///< screen-space bounding box for O(1) hit rejection
            juce::Point<float> start, end;       ///< screen coordinates of plugs
            juce::Rectangle<float> label;        ///< compact SendLevelBadge rect (screen)
            juce::String badgeText;
            bool badgeVisible = false;
            bool live = true;
            bool muted = false;
            bool automated = false;
            bool staticZero = false;
        };

        struct Jack
        {
            int node = -1;
            JackKind kind = JackKind::in;
        };

        struct VisualGroupRender
        {
            std::string id;
            std::string name;
            bool collapsed = false;
            bool locked = false;
            std::vector<int> memberChannels;
            juce::Rectangle<float> world;
            juce::Rectangle<float> headerWorld;
            juce::Rectangle<float> chevronScreen;
            int extIn = 0, extOut = 0, extSend = 0, extKey = 0;
        };

        struct RoleFrameRender
        {
            model::RoutingRoleFamily family = model::RoutingRoleFamily::other;
            juce::String title;
            juce::Rectangle<float> world;
        };

        // ------------------------------------------------------------------ geometry & camera
        [[nodiscard]] juce::Point<float> toScreen (juce::Point<float> p) const noexcept { return p * zoom + pan; }
        [[nodiscard]] juce::Rectangle<float> toScreen (juce::Rectangle<float> r) const noexcept
        {
            return { r.getX() * zoom + pan.x, r.getY() * zoom + pan.y, r.getWidth() * zoom, r.getHeight() * zoom };
        }
        [[nodiscard]] juce::Point<float> toWorld (juce::Point<float> p) const noexcept { return (p - pan) / zoom; }

        [[nodiscard]] juce::Rectangle<float> boxRect() const noexcept
        {
            return juce::Rectangle<float> (boxStart, boxEnd);
        }

        void ensureSyncedToSongCamera()
        {
            const int gen = studio.songGeneration();
            if (gen != lastSongGeneration)
            {
                lastSongGeneration = gen;
                fitted = false;
                selection.clear();
                selectedCable = -1;
                hoverLabel = hoverCable = hoverNode = -1;
                wheelSendKey = { -1, -1 };
            }
        }

        void applySavedCamera (const model::RoutingViewState& rv)
        {
            zoom = juce::jlimit (minGraphZoom, maxGraphZoom, rv.zoom);
            pan = { static_cast<float> (getWidth()) * 0.5f - rv.centerX * zoom,
                    static_cast<float> (getHeight()) * 0.5f - rv.centerY * zoom };
            geometryDirty = true;
        }

        void persistCameraState()
        {
            if (getWidth() <= 0 || getHeight() <= 0)
                return;
            auto rv = studio.project().routingView;
            rv.hasSavedCamera = true;
            rv.zoom = zoom;
            const auto center = toWorld ({ static_cast<float> (getWidth()) * 0.5f, static_cast<float> (getHeight()) * 0.5f });
            rv.centerX = center.x;
            rv.centerY = center.y;
            studio.updateRoutingViewState (rv);
        }

        void fitWorldRect (juce::Rectangle<float> box)
        {
            if (getWidth() <= 0 || getHeight() <= 0 || box.isEmpty())
                return;
            box = box.expanded (margin * 0.75f);
            zoom = juce::jlimit (minGraphZoom, 1.35f, std::min (static_cast<float> (getWidth()) / std::max (1.0f, box.getWidth()),
                                                                static_cast<float> (getHeight()) / std::max (1.0f, box.getHeight())));
            pan = { (static_cast<float> (getWidth()) - box.getWidth() * zoom) * 0.5f - box.getX() * zoom,
                    (static_cast<float> (getHeight()) - box.getHeight() * zoom) * 0.5f - box.getY() * zoom };
            fitted = true;
            geometryDirty = true;
            persistCameraState();
            repaint();
        }

        void handleWheelAt (juce::Point<float> pos, const juce::MouseWheelDetails& w, juce::ModifierKeys mods)
        {
            // Immediate unfocused hover-wheel on exposed SendLevelBadge (LV-01 / LV-02)
            if (const auto l = labelAt (pos); l >= 0 && ! mods.isCommandDown())
            {
                // Ignore pure horizontal scroll so trackpad horizontal gestures never mutate send gain
                if (std::abs (w.deltaY) < 1.0e-5f)
                    return;
                const auto cb = cables[static_cast<size_t> (l)];
                const auto& mixer = studio.project().mixer;
                if (cb.from <= 0 || cb.from >= static_cast<int> (mixer.size())
                    || cb.sendIndex < 0 || cb.sendIndex >= static_cast<int> (mixer[static_cast<size_t> (cb.from)].sends.size()))
                    return;
                const auto now = juce::Time::getMillisecondCounter();
                const std::pair<int, int> key { cb.from, cb.to };
                if (now - lastWheel > 700 || wheelSendKey != key || wheelSongGen != studio.songGeneration())
                    studio.checkpoint();
                lastWheel = now;
                wheelSendKey = key;
                wheelSongGen = studio.songGeneration();
                const auto& s = mixer[static_cast<size_t> (cb.from)].sends[static_cast<size_t> (cb.sendIndex)];
                const float nextGain = stepDb (s.level, (w.deltaY > 0.0f ? 1.0f : -1.0f) * (mods.isShiftDown() ? 0.1f : 1.0f));
                studio.setLiveSendLevel (cb.from, cb.to, nextGain);
                return;
            }
            if (mods.isCommandDown())
            {
                if (std::abs (w.deltaY) < 1.0e-5f)
                    return;
                const auto old = zoom;
                zoom = juce::jlimit (minGraphZoom, maxGraphZoom, zoom * (w.deltaY > 0.0f ? 1.12f : 1.0f / 1.12f));
                pan = pos - (pos - pan) * (zoom / old);
            }
            else
            {
                auto dx = w.deltaX, dy = w.deltaY;
                if (mods.isShiftDown()) std::swap (dx, dy);
                pan += juce::Point<float> (dx, dy) * 240.0f;
            }
            geometryDirty = true;
            persistCameraState();
            repaint();
        }

        Node* findNode (int id)
        {
            for (auto& n : nodes)
                if (n.id == id)
                    return &n;
            return nullptr;
        }

        const Node* findNode (int id) const
        {
            for (const auto& n : nodes)
                if (n.id == id)
                    return &n;
            return nullptr;
        }

        [[nodiscard]] bool isNodeLocked (int id) const noexcept
        {
            const auto& song = studio.project();
            if (isDestination (id))
            {
                const int pairIdx = id == 0 ? 0 : pairOf (id);
                if (const auto* d = model::findDestinationLayout (song.routingView, pairIdx))
                    if (d->locked)
                        return true;
                return id == 0 && ! song.mixer.empty() && song.mixer[0].routingLayout.locked;
            }
            if (id > 0 && id < static_cast<int> (song.mixer.size()))
                return song.mixer[static_cast<size_t> (id)].routingLayout.locked;
            return false;
        }

        [[nodiscard]] bool isDestinationAttached (int id) const noexcept
        {
            if (! isDestination (id))
                return false;
            const int pairIdx = id == 0 ? 0 : pairOf (id);
            if (const auto* d = model::findDestinationLayout (studio.project().routingView, pairIdx))
                return d->attached;
            return true;
        }

        // ------------------------------------------------------------------ view-owned cache (CPU-04)
        void ensureCache()
        {
            if (topologyDirty)
                rebuildTopologyCache();
            if (geometryDirty)
                rebuildGeometryCache();
        }

        void rebuildTopologyCache()
        {
            topologyDirty = false;
            geometryDirty = true;

            const auto& song = studio.project();
            const auto n = static_cast<int> (song.mixer.size());
            cachedMixGraph = song.mixGraph();
            cachedReachability.build (song, cachedMixGraph);
            cachedAutomatedSends = findAutomatedSends (song);
            cachedColumns = model::routing::graphColumns (song);
            cachedDevicePairs = devicePairs (studio);

            cachedHasKeyJack.assign (static_cast<size_t> (std::max (0, n)), false);
            cachedDescriptions.assign (static_cast<size_t> (std::max (0, n)), {});
            for (int c = 1; c < n; ++c)
            {
                cachedHasKeyJack[static_cast<size_t> (c)] = ! keyableEffects (studio, c).empty();
                cachedDescriptions[static_cast<size_t> (c)] = computeChannelDescription (song, c);
            }

            // Build node positions from RoutingChannelLayout (signed coords) & RoutingDestinationLayout
            int lastCol = 0;
            for (const auto col : cachedColumns)
                lastCol = std::max (lastCol, col);

            std::map<int, std::vector<int>> perColumn;
            for (int c = 1; c < n; ++c)
                perColumn[cachedColumns[static_cast<size_t> (c)]].push_back (c);

            std::vector<int> outputs { 0 };
            for (const auto k : cachedDevicePairs)
                outputs.push_back (deviceNode + k);

            size_t tallest = outputs.size();
            for (const auto& [col, list] : perColumn)
                tallest = std::max (tallest, list.size());

            auto autoPlace = [&] (int col, size_t row, size_t count)
            {
                const auto top = margin + (static_cast<float> (tallest) - static_cast<float> (count)) * rowGap * 0.5f;
                return juce::Point<float> (margin + static_cast<float> (col) * columnGap, top + static_cast<float> (row) * rowGap);
            };

            std::vector<Node> next;
            next.reserve (static_cast<size_t> (n) + outputs.size());

            for (const auto& [col, list] : perColumn)
                for (size_t i = 0; i < list.size(); ++i)
                {
                    const int c = list[i];
                    const auto& m = song.mixer[static_cast<size_t> (c)];
                    juce::Point<float> p;
                    if (m.routingLayout.placed && std::isfinite (m.routingLayout.x) && std::isfinite (m.routingLayout.y))
                        p = { m.routingLayout.x, m.routingLayout.y };
                    else if (m.graphX >= 0.0f && m.graphY >= 0.0f)
                        p = { m.graphX, m.graphY };
                    else
                        p = autoPlace (col, i, list.size());
                    next.push_back ({ c, { p.x, p.y, nodeWidth, nodeHeight }, false, {} });
                }

            // Place Master & hardware outputs (movable & rack-aware)
            const float defaultRackX = margin + static_cast<float> (std::max (1, lastCol)) * columnGap;
            const float defaultRackTop = margin + (static_cast<float> (tallest) - static_cast<float> (outputs.size())) * rowGap * 0.5f;
            const float rackBaseX = song.routingView.rackPlaced ? song.routingView.rackX : defaultRackX;
            const float rackBaseY = song.routingView.rackPlaced ? song.routingView.rackY : defaultRackTop;

            for (size_t i = 0; i < outputs.size(); ++i)
            {
                const int id = outputs[i];
                const int pairIdx = id == 0 ? 0 : pairOf (id);
                juce::Point<float> p { rackBaseX, rackBaseY + static_cast<float> (i) * rowGap };
                if (const auto* dl = model::findDestinationLayout (song.routingView, pairIdx);
                    dl != nullptr && dl->placed && std::isfinite (dl->x) && std::isfinite (dl->y))
                {
                    p = { dl->x, dl->y };
                }
                else if (id == 0 && n > 0)
                {
                    const auto& m0 = song.mixer[0];
                    if (m0.routingLayout.placed && std::isfinite (m0.routingLayout.x) && std::isfinite (m0.routingLayout.y))
                        p = { m0.routingLayout.x, m0.routingLayout.y };
                    else if (m0.graphX >= 0.0f && m0.graphY >= 0.0f)
                        p = { m0.graphX, m0.graphY };
                }
                next.push_back ({ id, { p.x, p.y, nodeWidth, nodeHeight }, false, {} });
            }

            nodes = std::move (next);
            selection.erase (std::remove_if (selection.begin(), selection.end(), [this] (int id) { return findNode (id) == nullptr; }), selection.end());

            // Build manual visual groups & mark collapsed members
            visualGroups.clear();
            std::map<std::uint64_t, int> keyToChannel;
            for (int c = 1; c < n; ++c)
                if (song.mixer[static_cast<size_t> (c)].routingLayout.layoutKey != 0)
                    keyToChannel[song.mixer[static_cast<size_t> (c)].routingLayout.layoutKey] = c;

            for (const auto& g : song.routingView.groups)
            {
                if (g.isAutoFamily)
                    continue;
                VisualGroupRender vg;
                vg.id = g.id;
                vg.name = g.name;
                vg.collapsed = g.collapsed;
                vg.locked = g.locked;
                for (const auto k : g.memberKeys)
                    if (const auto it = keyToChannel.find (k); it != keyToChannel.end())
                        vg.memberChannels.push_back (it->second);
                // Fallback match by channel.routingLayout.visualGroupId
                if (vg.memberChannels.empty())
                    for (int c = 1; c < n; ++c)
                        if (song.mixer[static_cast<size_t> (c)].routingLayout.visualGroupId == g.id)
                            vg.memberChannels.push_back (c);
                if (vg.memberChannels.empty())
                    continue;
                std::sort (vg.memberChannels.begin(), vg.memberChannels.end());
                vg.memberChannels.erase (std::unique (vg.memberChannels.begin(), vg.memberChannels.end()), vg.memberChannels.end());

                if (vg.collapsed)
                {
                    for (const auto ch : vg.memberChannels)
                        if (auto* node = findNode (ch))
                        {
                            node->hiddenByGroup = true;
                            node->collapsedGroupId = vg.id;
                        }
                }
                vg.world = { g.x, g.y, collapsedGroupW, collapsedGroupH };
                visualGroups.push_back (std::move (vg));
            }

            recomputeGroupAndRackFrames();
        }

        void recomputeGroupAndRackFrames()
        {
            const auto& song = studio.project();
            const auto n = static_cast<int> (song.mixer.size());

            // Manual visual group frames + external connection counts for collapsed cards
            for (auto& vg : visualGroups)
            {
                std::set<int> members (vg.memberChannels.begin(), vg.memberChannels.end());
                vg.extIn = vg.extOut = vg.extSend = vg.extKey = 0;
                for (int c = 1; c < n; ++c)
                {
                    const auto& m = song.mixer[static_cast<size_t> (c)];
                    const bool fromIn = members.count (c) > 0;
                    if (m.directOut >= 0)
                    {
                        const int to = m.directOut > 0 ? deviceNode + m.directOut : m.output;
                        const bool toIn = members.count (to) > 0;
                        if (fromIn && ! toIn) ++vg.extOut;
                        else if (! fromIn && toIn) ++vg.extIn;
                    }
                    for (const auto& sd : m.sends)
                    {
                        const bool toIn = members.count (sd.target) > 0;
                        if (fromIn && ! toIn) ++vg.extSend;
                        else if (! fromIn && toIn) ++vg.extIn;
                    }
                    for (const auto& fx : m.effects)
                        if (fx.sidechain > 0 && fx.sidechain < n && fx.sidechain != c)
                        {
                            const bool srcIn = members.count (fx.sidechain) > 0;
                            if (fromIn && ! srcIn) ++vg.extKey;
                            else if (! fromIn && srcIn) ++vg.extKey;
                        }
                }

                juce::Rectangle<float> box;
                bool have = false;
                for (const auto ch : vg.memberChannels)
                    if (const auto* node = findNode (ch))
                    {
                        box = have ? box.getUnion (node->world) : node->world;
                        have = true;
                    }
                if (vg.collapsed)
                {
                    const auto modelGrp = std::find_if (song.routingView.groups.begin(), song.routingView.groups.end(),
                                                        [&] (const model::RoutingVisualGroup& g) { return g.id == vg.id; });
                    const float cx = (modelGrp != song.routingView.groups.end() && (modelGrp->x != 0.0f || modelGrp->y != 0.0f))
                                         ? modelGrp->x
                                         : (have ? box.getX() : 0.0f);
                    const float cy = (modelGrp != song.routingView.groups.end() && (modelGrp->x != 0.0f || modelGrp->y != 0.0f))
                                         ? modelGrp->y
                                         : (have ? box.getY() : 0.0f);
                    if (mode != Mode::moveGroup || dragGroupId != vg.id)
                        vg.world = { cx, cy, collapsedGroupW, collapsedGroupH };
                    vg.headerWorld = vg.world;
                }
                else if (have)
                {
                    vg.world = { box.getX() - groupPad, box.getY() - groupHeaderH - 8.0f,
                                 box.getWidth() + groupPad * 2.0f, box.getHeight() + groupHeaderH + groupPad + 8.0f };
                    vg.headerWorld = { vg.world.getX(), vg.world.getY(), vg.world.getWidth(), groupHeaderH };
                }
            }

            // Automatic role-family frames (visual only, never mutates MixerChannel::role)
            roleFrames.clear();
            if (song.routingView.groupByRole)
            {
                std::map<model::RoutingRoleFamily, juce::Rectangle<float>> famBoxes;
                std::map<model::RoutingRoleFamily, int> famCounts;
                for (const auto& node : nodes)
                {
                    if (node.hiddenByGroup || isDestination (node.id) || node.id <= 0 || node.id >= n)
                        continue;
                    if (! song.mixer[static_cast<size_t> (node.id)].routingLayout.visualGroupId.empty())
                        continue;
                    const auto fam = model::roleFamilyFor (song, node.id);
                    if (famCounts[fam]++ == 0)
                        famBoxes[fam] = node.world;
                    else
                        famBoxes[fam] = famBoxes[fam].getUnion (node.world);
                }
                for (const auto& [fam, box] : famBoxes)
                {
                    RoleFrameRender rf;
                    rf.family = fam;
                    rf.title = juce::String (model::roleFamilyName (fam)) + " (" + juce::String (famCounts[fam]) + ")";
                    rf.world = { box.getX() - 12.0f, box.getY() - 24.0f, box.getWidth() + 24.0f, box.getHeight() + 36.0f };
                    roleFrames.push_back (std::move (rf));
                }
            }

            // Outputs Rack frame around attached destination nodes
            hasRackFrame = false;
            juce::Rectangle<float> attachedBox;
            for (const auto& node : nodes)
                if (isDestination (node.id) && isDestinationAttached (node.id))
                {
                    attachedBox = hasRackFrame ? attachedBox.getUnion (node.world) : node.world;
                    hasRackFrame = true;
                }
            if (hasRackFrame)
            {
                rackWorld = { attachedBox.getX() - rackPad, attachedBox.getY() - rackHeaderH - 8.0f,
                              attachedBox.getWidth() + rackPad * 2.0f, attachedBox.getHeight() + rackHeaderH + rackPad + 8.0f };
                rackHeaderWorld = { rackWorld.getX(), rackWorld.getY(), rackWorld.getWidth(), rackHeaderH };
            }
        }

        void rebuildGeometryCache()
        {
            geometryDirty = false;
            cables.clear();

            // Update group chevron screen rects
            for (auto& vg : visualGroups)
            {
                const auto hdr = toScreen (vg.headerWorld);
                vg.chevronScreen = { hdr.getX() + 6.0f, hdr.getCentreY() - 8.0f, 16.0f, 16.0f };
            }

            const auto& song = studio.project();
            const auto n = static_cast<int> (song.mixer.size());

            auto endpointFor = [this] (int nodeId, JackKind kind) -> std::optional<juce::Point<float>>
            {
                const auto* node = findNode (nodeId);
                if (node == nullptr)
                    return std::nullopt;
                if (! node->hiddenByGroup)
                    return jackPoint (nodeId, kind);
                for (const auto& vg : visualGroups)
                    if (vg.id == node->collapsedGroupId)
                    {
                        const auto r = toScreen (vg.world);
                        if (kind == JackKind::in || kind == JackKind::key)
                            return juce::Point<float> (r.getX(), r.getCentreY());
                        return juce::Point<float> (r.getRight(), r.getCentreY());
                    }
                return std::nullopt;
            };

            auto sameCollapsedGroup = [this] (int a, int b) -> bool
            {
                const auto* na = findNode (a);
                const auto* nb = findNode (b);
                return na != nullptr && nb != nullptr && na->hiddenByGroup && nb->hiddenByGroup
                       && ! na->collapsedGroupId.empty() && na->collapsedGroupId == nb->collapsedGroupId;
            };

            const float dashScale = std::max (0.75f, zoom);
            const float sendPattern[] { 7.0f, 5.0f };
            const float keyPattern[]  { 2.0f, 4.0f };

            auto finalizeCable = [&] (Cable cb)
            {
                cb.bounds = cb.path.getBounds().expanded (8.0f);
                if (cb.kind != CableKind::output)
                {
                    juce::PathStrokeType (1.8f * dashScale, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)
                        .createDashedStroke (cb.dashedPath, cb.path, cb.kind == CableKind::send ? sendPattern : keyPattern, 2);
                }
                cables.push_back (std::move (cb));
            };

            for (int c = 1; c < n; ++c)
            {
                const auto& m = song.mixer[static_cast<size_t> (c)];
                const bool audible = c < static_cast<int> (cachedMixGraph.audible.size()) && cachedMixGraph.audible[static_cast<size_t> (c)];

                if (m.directOut >= 0)
                {
                    const int target = m.directOut > 0 ? deviceNode + m.directOut : m.output;
                    if (! sameCollapsedGroup (c, target))
                    {
                        const auto a = endpointFor (c, JackKind::out);
                        const auto b = endpointFor (target, JackKind::in);
                        if (a && b)
                        {
                            Cable cb;
                            cb.kind = CableKind::output;
                            cb.from = c;
                            cb.to = target;
                            cb.live = audible;
                            cb.start = *a;
                            cb.end = *b;
                            cb.path = curve (cb.start, cb.end);
                            finalizeCable (std::move (cb));
                        }
                    }
                }

                for (size_t s = 0; s < m.sends.size(); ++s)
                {
                    const auto& sd = m.sends[s];
                    if (sameCollapsedGroup (c, sd.target))
                        continue;
                    const auto a = endpointFor (c, JackKind::send);
                    const auto b = endpointFor (sd.target, JackKind::in);
                    if (! a || ! b)
                        continue;
                    const bool automated = cachedAutomatedSends.count ({ c, sd.target }) > 0;
                    const bool staticZero = ! sd.muted && ! automated && sd.level <= 0.0f;
                    Cable cb;
                    cb.kind = CableKind::send;
                    cb.from = c;
                    cb.to = sd.target;
                    cb.sendIndex = static_cast<int> (s);
                    cb.muted = sd.muted;
                    cb.automated = automated;
                    cb.staticZero = staticZero;
                    // Truthful live state (Image 5): static 0.0f without automation is dimmed/inactive,
                    // whereas automated 0.0f remains live!
                    cb.live = audible && ! sd.muted && (sd.level > 0.0f || automated);
                    cb.start = *a;
                    cb.end = *b;
                    cb.path = curve (cb.start, cb.end);
                    cb.badgeText = formatSendBadgeText (sd, automated);
                    finalizeCable (std::move (cb));
                }

                for (const auto& e : m.effects)
                    if (e.sidechain > 0 && e.sidechain < n && e.sidechain != c && ! sameCollapsedGroup (c, e.sidechain))
                    {
                        const auto dstPt = endpointFor (c, JackKind::key);
                        const auto srcPt = endpointFor (e.sidechain, JackKind::out);
                        if (! dstPt || ! srcPt)
                            continue;
                        Cable cb;
                        cb.kind = CableKind::key;
                        cb.from = c;
                        cb.to = e.sidechain;
                        cb.effect = e.id;
                        cb.start = *dstPt;
                        cb.end = *srcPt;
                        cb.path = curve (cb.end, cb.start);
                        finalizeCable (std::move (cb));
                    }
            }

            updateBadgeVisibilityAndPlacement();
        }

        void updateBadgeVisibilityAndPlacement()
        {
            const auto lMode = studio.project().routingView.labelMode;
            int sendCount = 0;
            for (const auto& cb : cables)
                if (cb.kind == CableKind::send)
                    ++sendCount;

            // Collect obstacle rectangles (visible node cards, collapsed group cards, rack/group headers)
            std::vector<juce::Rectangle<float>> obstacles;
            obstacles.reserve (nodes.size() + visualGroups.size() + 2);
            for (const auto& n : nodes)
                if (! n.hiddenByGroup)
                    obstacles.push_back (toScreen (n.world).expanded (6.0f));
            for (const auto& vg : visualGroups)
                obstacles.push_back (toScreen (vg.collapsed ? vg.world : vg.headerWorld).expanded (4.0f));
            if (hasRackFrame)
                obstacles.push_back (toScreen (rackHeaderWorld).expanded (4.0f));

            std::vector<juce::Rectangle<float>> placedBadges;
            const auto badgeFont = monoFont (10.0f);

            for (size_t i = 0; i < cables.size(); ++i)
            {
                auto& cb = cables[i];
                if (cb.kind != CableKind::send)
                    continue;

                const bool isFocused = static_cast<int> (i) == hoverCable
                                    || static_cast<int> (i) == hoverLabel
                                    || static_cast<int> (i) == selectedCable
                                    || cb.from == hoverNode || cb.to == hoverNode
                                    || std::find (selection.begin(), selection.end(), cb.from) != selection.end()
                                    || std::find (selection.begin(), selection.end(), cb.to) != selection.end();

                bool show = false;
                switch (lMode)
                {
                    case model::RoutingLabelMode::always:
                        show = true;
                        break;
                    case model::RoutingLabelMode::onFocus:
                        show = isFocused;
                        break;
                    case model::RoutingLabelMode::autoSmart:
                        show = isFocused || (zoom >= 0.62f && sendCount <= 40);
                        break;
                }
                cb.badgeVisible = show;
                if (! show)
                {
                    cb.label = {};
                    continue;
                }

                const float textW = juce::GlyphArrangement::getStringWidth (badgeFont, cb.badgeText);
                const float bw = std::clamp (textW + 12.0f, 44.0f, 76.0f);
                const float bh = 16.0f;

                const float len = cb.path.getLength();
                const auto dir = cb.end - cb.start;
                const float dLen = std::max (1.0f, std::hypot (dir.x, dir.y));
                const juce::Point<float> normal (-dir.y / dLen, dir.x / dLen);

                const float tCandidates[] { 0.50f, 0.42f, 0.58f, 0.34f, 0.66f, 0.28f, 0.72f };
                const float offCandidates[] { 0.0f, -14.0f, 14.0f, -26.0f, 26.0f };

                juce::Rectangle<float> bestRect = juce::Rectangle<float> (bw, bh).withCentre (cb.path.getPointAlongPath (len * 0.5f));
                int bestPenalty = 1000000;

                for (const float t : tCandidates)
                {
                    const auto basePt = cb.path.getPointAlongPath (len * t);
                    for (const float off : offCandidates)
                    {
                        const auto candidate = juce::Rectangle<float> (bw, bh).withCentre (basePt + normal * off);
                        int penalty = 0;
                        for (const auto& ob : obstacles)
                            if (candidate.intersects (ob))
                                penalty += 100;
                        for (const auto& pb : placedBadges)
                            if (candidate.intersects (pb.expanded (2.0f)))
                                penalty += 50;
                        if (penalty == 0)
                        {
                            bestRect = candidate;
                            bestPenalty = 0;
                            break;
                        }
                        if (penalty < bestPenalty)
                        {
                            bestPenalty = penalty;
                            bestRect = candidate;
                        }
                    }
                    if (bestPenalty == 0)
                        break;
                }
                cb.label = bestRect;
                placedBadges.push_back (bestRect);
            }
        }

        [[nodiscard]] juce::Point<float> jackPoint (int node, JackKind kind) const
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

        [[nodiscard]] bool hasJack (int node, JackKind kind) const noexcept
        {
            if (isDevice (node) || node == 0)
                return kind == JackKind::in;
            if (kind == JackKind::key)
                return node > 0 && node < static_cast<int> (cachedHasKeyJack.size()) && cachedHasKeyJack[static_cast<size_t> (node)];
            return true;
        }

        Jack jackAt (juce::Point<float> pos) const
        {
            const auto radius = std::max (8.0f, 9.0f * zoom);
            for (auto it = nodes.rbegin(); it != nodes.rend(); ++it)
            {
                if (it->hiddenByGroup) continue;
                for (const auto kind : { JackKind::out, JackKind::send, JackKind::key, JackKind::in })
                    if (hasJack (it->id, kind) && jackPoint (it->id, kind).getDistanceFrom (pos) <= radius)
                        return { it->id, kind };
            }
            return {};
        }

        int nodeAt (juce::Point<float> pos) const
        {
            for (auto it = nodes.rbegin(); it != nodes.rend(); ++it)
                if (! it->hiddenByGroup && toScreen (it->world).expanded (2.0f).contains (pos))
                    return it->id;
            return -1;
        }

        int labelAt (juce::Point<float> pos) const
        {
            // Only exposed (badgeVisible == true) send badges can be hit! (LV-02)
            for (size_t i = cables.size(); i-- > 0;)
                if (cables[i].kind == CableKind::send && cables[i].badgeVisible && cables[i].label.expanded (2.0f).contains (pos))
                    return static_cast<int> (i);
            return -1;
        }

        int groupHeaderAt (juce::Point<float> pos) const
        {
            for (size_t i = visualGroups.size(); i-- > 0;)
                if (toScreen (visualGroups[i].headerWorld).contains (pos))
                    return static_cast<int> (i);
            return -1;
        }

        bool rackHeaderAt (juce::Point<float> pos) const
        {
            return hasRackFrame && toScreen (rackHeaderWorld).contains (pos);
        }

        int cableAt (juce::Point<float> pos) const
        {
            int best = -1;
            float bestDistance = 6.0f;
            for (size_t i = 0; i < cables.size(); ++i)
            {
                if (! cables[i].bounds.contains (pos))
                    continue;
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

        [[nodiscard]] juce::String computeChannelDescription (const model::Project& song, int id) const
        {
            if (id <= 0 || id >= static_cast<int> (song.mixer.size()))
                return {};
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

        void paintRoleFrame (juce::Graphics& g, const RoleFrameRender& rf) const
        {
            const auto r = toScreen (rf.world);
            if (! r.intersects (getLocalBounds().toFloat().expanded (20.0f)))
                return;
            g.setColour (colour::raised.withAlpha (0.28f));
            g.fillRoundedRectangle (r, size::radius + 2.0f);
            g.setColour (colour::line.withAlpha (0.55f));
            g.drawRoundedRectangle (r.reduced (0.5f), size::radius + 2.0f, 1.0f);
            g.setFont (font (type::caption, Weight::semibold));
            g.setColour (colour::textDim);
            g.drawText (rf.title, r.withHeight (20.0f).reduced (10.0f, 0.0f), juce::Justification::centredLeft, true);
        }

        void paintVisualGroupFrame (juce::Graphics& g, const VisualGroupRender& vg) const
        {
            const auto r = toScreen (vg.world);
            if (! r.intersects (getLocalBounds().toFloat().expanded (20.0f)))
                return;
            g.setColour (colour::panel.withAlpha (0.65f));
            g.fillRoundedRectangle (r, size::radius + 3.0f);
            g.setColour (colour::accent.withAlpha (0.45f));
            g.drawRoundedRectangle (r.reduced (0.5f), size::radius + 3.0f, 1.2f);

            const auto hdr = toScreen (vg.headerWorld);
            g.setColour (colour::control.withAlpha (0.85f));
            g.fillRoundedRectangle (hdr, size::radius);
            g.setColour (colour::text);
            g.setFont (font (type::caption, Weight::semibold));
            const auto title = juce::String::fromUTF8 ("\xe2\x96\xbe ") + juce::String::fromUTF8 (vg.name.c_str())
                               + " (" + juce::String (static_cast<int> (vg.memberChannels.size())) + ")"
                               + (vg.locked ? juce::String (" [Locked]") : juce::String());
            g.drawText (title, hdr.reduced (8.0f, 0.0f), juce::Justification::centredLeft, true);
        }

        void paintCollapsedGroupCard (juce::Graphics& g, const VisualGroupRender& vg) const
        {
            const auto r = toScreen (vg.world);
            if (! r.intersects (getLocalBounds().toFloat().expanded (20.0f)))
                return;
            g.setColour (colour::raised);
            g.fillRoundedRectangle (r, size::radius);
            g.setColour (colour::accent);
            g.drawRoundedRectangle (r.reduced (0.5f), size::radius, 1.5f);

            auto inner = r.reduced (10.0f * std::max (0.6f, zoom), 6.0f * std::max (0.6f, zoom));
            const auto scale = juce::jlimit (0.75f, 1.25f, zoom);
            g.setColour (colour::text);
            g.setFont (font (type::label * scale, Weight::semibold));
            g.drawText (juce::String::fromUTF8 ("\xe2\x96\xb8 ") + juce::String::fromUTF8 (vg.name.c_str())
                        + " (" + juce::String (static_cast<int> (vg.memberChannels.size())) + " ch)",
                        inner.removeFromTop (18.0f * scale), juce::Justification::centredLeft, true);

            juce::StringArray counts;
            if (vg.extIn > 0)   counts.add (juce::String (vg.extIn) + " in");
            if (vg.extOut > 0)  counts.add (juce::String (vg.extOut) + " out");
            if (vg.extSend > 0) counts.add (juce::String (vg.extSend) + " send");
            if (vg.extKey > 0)  counts.add (juce::String (vg.extKey) + " key");
            g.setColour (colour::textDim);
            g.setFont (font (type::caption * scale));
            g.drawText (counts.isEmpty() ? juce::String ("Collapsed group") : counts.joinIntoString (juce::String::fromUTF8 (" \xc2\xb7 ")),
                        inner, juce::Justification::centredLeft, true);
        }

        void paintOutputRackFrame (juce::Graphics& g) const
        {
            const auto r = toScreen (rackWorld);
            if (! r.intersects (getLocalBounds().toFloat().expanded (20.0f)))
                return;
            g.setColour (colour::panel.withAlpha (0.55f));
            g.fillRoundedRectangle (r, size::radius + 3.0f);
            g.setColour (colour::lineStrong.withAlpha (0.7f));
            g.drawRoundedRectangle (r.reduced (0.5f), size::radius + 3.0f, 1.0f);

            const auto hdr = toScreen (rackHeaderWorld);
            g.setColour (colour::control.withAlpha (0.9f));
            g.fillRoundedRectangle (hdr, size::radius);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::semibold));
            const auto label = studio.project().routingView.rackLocked ? juce::String ("OUTPUTS RACK [LOCKED]") : juce::String ("OUTPUTS RACK");
            g.drawText (label, hdr.reduced (10.0f, 0.0f), juce::Justification::centredLeft, true);
        }

        void paintCable (juce::Graphics& g, const Cable& cb, bool highlighted) const
        {
            if (! cb.bounds.intersects (g.getClipBounds().toFloat().expanded (8.0f)))
                return;
            const bool fromSelected = std::find (selection.begin(), selection.end(), cb.from) != selection.end()
                                   || std::find (selection.begin(), selection.end(), cb.to) != selection.end();
            auto c = cb.kind == CableKind::key ? colour::solo : partColour (studio.project(), cb.from, colour::textDim);
            if (! cb.live && ! highlighted)
                c = colour::textFaint;
            const auto width = (highlighted ? 2.8f : fromSelected ? 2.4f : 1.8f) * std::max (0.75f, zoom);
            g.setColour (c);
            if (cb.kind == CableKind::output)
                g.strokePath (cb.path, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            else if (highlighted || fromSelected)
            {
                juce::Path dashed;
                const float send[] { 7.0f, 5.0f }, key[] { 2.0f, 4.0f };
                juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)
                    .createDashedStroke (dashed, cb.path, cb.kind == CableKind::send ? send : key, 2);
                g.fillPath (dashed);
            }
            else
            {
                g.fillPath (cb.dashedPath);
            }
            const auto tip = cb.kind == CableKind::key ? cb.start : cb.end;
            juce::Path head;
            head.addTriangle (tip.translated (-7.0f, -4.5f), tip.translated (-7.0f, 4.5f), tip);
            g.fillPath (head);
        }

        void paintSendLabel (juce::Graphics& g, const Cable& cb, bool hovered) const
        {
            if (! cb.label.intersects (g.getClipBounds().toFloat().expanded (4.0f)))
                return;
            g.setColour (hovered ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (cb.label, cb.label.getHeight() * 0.5f);
            g.setColour (hovered ? colour::accent : (cb.automated ? colour::accent.withAlpha (0.65f) : colour::line));
            g.drawRoundedRectangle (cb.label.reduced (0.5f), cb.label.getHeight() * 0.5f, 1.0f);
            g.setColour (cb.muted || cb.staticZero ? colour::textFaint : colour::text);
            g.setFont (monoFont (10.0f));
            g.drawText (cb.badgeText, cb.label, juce::Justification::centred, false);
        }

        void paintNode (juce::Graphics& g, const Node& n) const
        {
            const auto r = toScreen (n.world);
            if (! r.intersects (g.getClipBounds().toFloat().expanded (20.0f)))
                return;
            const auto& song = studio.project();
            const bool selected = std::find (selection.begin(), selection.end(), n.id) != selection.end();
            const bool device = isDevice (n.id);
            const bool available = ! device || pairOf (n.id) <= studio.player().deviceOutputPairs();
            const bool audible = device || n.id >= static_cast<int> (cachedMixGraph.audible.size()) || cachedMixGraph.audible[static_cast<size_t> (n.id)];

            g.setColour (n.id == 0 || device ? colour::raised.brighter (0.04f) : colour::raised);
            g.fillRoundedRectangle (r, size::radius);
            const auto part = device ? colour::textDim : partColour (song, n.id, n.id == 0 ? colour::accent : colour::textFaint);
            if (! device)
            {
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

            const auto scale = juce::jlimit (0.72f, 1.3f, zoom);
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
            top.removeFromLeft (6.0f * scale);

            if (! device && n.id > 0)
            {
                const auto icon = model::icons::forChannel (song, n.id);
                const auto box = top.withWidth (top.getHeight());
                if (icon.valid() && ui::drawInstrumentIcon (g, icon, box))
                    top.removeFromLeft (box.getWidth() + 4.0f * scale);
            }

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
            if (isNodeLocked (n.id))
                tag ("L", colour::textDim);
            if (! device && n.id > 0 && n.id < static_cast<int> (song.mixer.size()))
            {
                const auto& m = song.mixer[static_cast<size_t> (n.id)];
                if (m.solo) tag ("S", colour::solo);
                if (m.muted) tag ("M", colour::mute);
            }

            g.setColour (audible ? colour::text : colour::textFaint);
            g.setFont (font (type::label * scale, Weight::semibold));
            g.drawText (channelName (song, n.id), top, juce::Justification::centredLeft, true);

            inner.removeFromTop (3.0f * scale);
            g.setFont (font (type::caption * scale));
            g.setColour (colour::textDim);
            const auto desc = device ? (available ? juce::String ("Past the master") : juce::String ("Not on this device"))
                            : n.id == 0 ? juce::String ("To device outputs 1/2")
                            : (n.id < static_cast<int> (cachedDescriptions.size()) ? cachedDescriptions[static_cast<size_t> (n.id)] : juce::String());
            g.drawText (desc, inner.removeFromTop (15.0f * scale), juce::Justification::centredLeft, true);

            // Level bar along bottom edge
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

            // Jacks
            for (const auto kind : { JackKind::in, JackKind::out, JackKind::send, JackKind::key })
            {
                if (! hasJack (n.id, kind))
                    continue;
                const auto p = jackPoint (n.id, kind);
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

        [[nodiscard]] juce::String targetRefusal (int target) const
        {
            const auto& song = studio.project();
            if (patchKind == CableKind::key)
            {
                if (isDevice (target) || target <= 0)
                    return "A key comes from a mixer channel";
                if (target == patchFrom)
                    return "A channel already keys itself";
                return cachedReachability.canOutputTo (target, patchFrom) ? juce::String() : juce::String ("That would make a loop");
            }
            if (mode == Mode::replug && patchKind == CableKind::send && activeCable >= 0 && activeCable < static_cast<int> (cables.size()))
            {
                if (target == patchFrom) return "A channel cannot feed itself";
                if (target == 0 || isDevice (target)) return "Sends go to a bus, not to an output";
                const auto& m = song.mixer[static_cast<size_t> (patchFrom)];
                const int oldIdx = cables[static_cast<size_t> (activeCable)].sendIndex;
                for (size_t i = 0; i < m.sends.size(); ++i)
                    if (static_cast<int> (i) != oldIdx && m.sends[i].target == target)
                        return "Already sent there";
                return cachedReachability.canOutputTo (patchFrom, target) ? juce::String() : juce::String ("That would make a loop");
            }
            return refusalFast (song, patchFrom, target, patchKind == CableKind::send, &cachedReachability);
        }

        void paintPatchPreview (juce::Graphics& g) const
        {
            if (! dragged)
                return;
            auto end = dragPos;
            if (hoverTarget >= 0)
                end = jackPoint (hoverTarget, patchKind == CableKind::key ? JackKind::out : JackKind::in);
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

        // ------------------------------------------------------------------ visual-only layout commits (0 setProject!)
        void commitMove (bool viaRackHeader, const std::string& label)
        {
            if (moveStart.empty())
                return;
            auto before = studio.project();
            auto& song = studio.project();
            model::ensureRoutingLayoutKeys (song);

            for (const auto& [id, start] : moveStart)
            {
                const auto* node = findNode (id);
                if (node == nullptr)
                    continue;
                const float nx = std::round (node->world.getX());
                const float ny = std::round (node->world.getY());
                if (isDestination (id))
                {
                    const int pairIdx = id == 0 ? 0 : pairOf (id);
                    auto& dl = model::ensureDestinationLayout (song.routingView, pairIdx);
                    dl.placed = true;
                    dl.x = nx;
                    dl.y = ny;
                    if (! viaRackHeader)
                        dl.attached = false;   // dragging an individual output card detaches it from the rack (WS-05)
                    if (id == 0 && ! song.mixer.empty())
                    {
                        song.mixer[0].routingLayout.placed = true;
                        song.mixer[0].routingLayout.x = nx;
                        song.mixer[0].routingLayout.y = ny;
                        song.mixer[0].routingLayout.manualPin = true;
                        song.mixer[0].graphX = nx >= 0.0f ? nx : -1.0f;
                        song.mixer[0].graphY = ny >= 0.0f ? ny : -1.0f;
                    }
                }
                else if (id > 0 && id < static_cast<int> (song.mixer.size()))
                {
                    auto& mc = song.mixer[static_cast<size_t> (id)];
                    mc.routingLayout.placed = true;
                    mc.routingLayout.x = nx;
                    mc.routingLayout.y = ny;
                    mc.routingLayout.manualPin = true;
                    mc.graphX = nx >= 0.0f ? nx : -1.0f;
                    mc.graphY = ny >= 0.0f ? ny : -1.0f;
                }
            }
            if (viaRackHeader && hasRackFrame)
            {
                song.routingView.rackPlaced = true;
                song.routingView.rackX = std::round (rackWorld.getX() + rackPad);
                song.routingView.rackY = std::round (rackWorld.getY() + rackHeaderH + 8.0f);
            }
            studio.commitRoutingLayout (std::move (before), label.empty() ? "Move routing nodes" : label);
        }

        void commitGroupMove()
        {
            if (dragGroupId.empty())
                return;
            auto before = studio.project();
            auto& song = studio.project();
            model::ensureRoutingLayoutKeys (song);

            for (const auto& [id, start] : moveStart)
                if (const auto* node = findNode (id); node != nullptr && id > 0 && id < static_cast<int> (song.mixer.size()))
                {
                    auto& mc = song.mixer[static_cast<size_t> (id)];
                    mc.routingLayout.placed = true;
                    mc.routingLayout.x = std::round (node->world.getX());
                    mc.routingLayout.y = std::round (node->world.getY());
                    mc.routingLayout.manualPin = true;
                    mc.graphX = mc.routingLayout.x >= 0.0f ? mc.routingLayout.x : -1.0f;
                    mc.graphY = mc.routingLayout.y >= 0.0f ? mc.routingLayout.y : -1.0f;
                }
            for (const auto& vg : visualGroups)
                if (vg.id == dragGroupId)
                    for (auto& g : song.routingView.groups)
                        if (g.id == dragGroupId)
                        {
                            g.x = std::round (vg.world.getX());
                            g.y = std::round (vg.world.getY());
                        }
            studio.commitRoutingLayout (std::move (before), "Move visual group");
        }

        // ------------------------------------------------------------------ audio edits
        void dropPatch (bool replug, juce::Point<float> pos)
        {
            const auto target = nodeAt (pos);
            const auto from = patchFrom;
            const auto sendIndex = replug && activeCable >= 0 && activeCable < static_cast<int> (cables.size())
                                       ? cables[static_cast<size_t> (activeCable)].sendIndex : -1;
            const auto effect = replug && activeCable >= 0 && activeCable < static_cast<int> (cables.size())
                                    ? cables[static_cast<size_t> (activeCable)].effect : model::invalidId;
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
                            if (sendIndex < 0 || sendIndex >= static_cast<int> (sends.size())) return false;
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
                        if (index < 0 || index >= static_cast<int> (sends.size())) return false;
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
                    studio.setMessage ("Only buses nothing plays through can be deleted (outputs are never deleted)");
                return;
            }
            std::sort (doomed.rbegin(), doomed.rend());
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

        void promptCreateVisualGroup()
        {
            if (selectedChannels().empty())
            {
                studio.setMessage ("Select one or more mixer channels to create a visual group.");
                return;
            }
            auto* w = new juce::AlertWindow ("Create visual group", "Visual groups organize cards on the canvas without changing audio routing.", juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", "Group " + juce::String (static_cast<int> (studio.project().routingView.groups.size()) + 1));
            w->addButton ("Create", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int result)
            {
                if (result != 1) return;
                createVisualGroupFromSelection (w->getTextEditorContents ("name"));
            }), true);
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
                if (result != 1) return;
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
                if (c == channel) continue;
                const bool ok = refusalFast (song, channel, c, send, &cachedReachability).isEmpty();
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
                for (const auto k : cachedDevicePairs)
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

        void toggleDestinationLock (int nodeId)
        {
            auto before = studio.project();
            const int pairIdx = nodeId == 0 ? 0 : pairOf (nodeId);
            auto& dl = model::ensureDestinationLayout (studio.project().routingView, pairIdx);
            dl.locked = ! dl.locked;
            if (nodeId == 0 && ! studio.project().mixer.empty())
                studio.project().mixer[0].routingLayout.locked = dl.locked;
            studio.commitRoutingLayout (std::move (before), dl.locked ? "Lock output position" : "Unlock output position");
        }

        void toggleDestinationAttach (int nodeId)
        {
            auto before = studio.project();
            const int pairIdx = nodeId == 0 ? 0 : pairOf (nodeId);
            auto& dl = model::ensureDestinationLayout (studio.project().routingView, pairIdx);
            dl.attached = ! dl.attached;
            if (dl.attached)
                dl.placed = false;   // snap cleanly back into Outputs Rack column
            studio.commitRoutingLayout (std::move (before), dl.attached ? "Reattach output to rack" : "Detach output from rack");
        }

        void showRackMenu()
        {
            juce::PopupMenu menu;
            menu.addSectionHeader ("Outputs Rack");
            const bool locked = studio.project().routingView.rackLocked;
            menu.addItem ("Lock Outputs Rack", true, locked, [this]
            {
                auto before = studio.project();
                studio.project().routingView.rackLocked = ! studio.project().routingView.rackLocked;
                studio.commitRoutingLayout (std::move (before), studio.project().routingView.rackLocked ? "Lock Outputs Rack" : "Unlock Outputs Rack");
            });
            menu.addItem ("Reattach all outputs", [this]
            {
                auto before = studio.project();
                for (auto& d : studio.project().routingView.destinations)
                {
                    d.attached = true;
                    d.placed = false;
                }
                if (! studio.project().mixer.empty())
                {
                    studio.project().mixer[0].routingLayout.placed = false;
                    studio.project().mixer[0].graphX = studio.project().mixer[0].graphY = -1.0f;
                }
                studio.commitRoutingLayout (std::move (before), "Reattach all outputs");
            });
            menu.addItem ("Fit Outputs Rack", [this]
            {
                if (hasRackFrame)
                    fitWorldRect (rackWorld);
            });
            showMenu (menu);
        }

        void showVisualGroupMenu (const std::string& groupId)
        {
            const auto it = std::find_if (studio.project().routingView.groups.begin(), studio.project().routingView.groups.end(),
                                          [&] (const model::RoutingVisualGroup& g) { return g.id == groupId; });
            if (it == studio.project().routingView.groups.end())
                return;
            const auto name = juce::String::fromUTF8 (it->name.c_str());
            const bool collapsed = it->collapsed;
            const bool locked = it->locked;

            juce::PopupMenu menu;
            menu.addSectionHeader ("Visual Group: " + name);
            menu.addItem (collapsed ? "Expand group" : "Collapse group", [this, groupId] { toggleVisualGroupCollapsed (groupId); });
            menu.addItem ("Rename group...", [this, groupId, name]
            {
                auto* w = new juce::AlertWindow ("Rename visual group", {}, juce::MessageBoxIconType::NoIcon);
                w->addTextEditor ("name", name);
                w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
                w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                w->enterModalState (true, juce::ModalCallbackFunction::create ([this, groupId, w] (int result)
                {
                    if (result != 1) return;
                    const auto next = w->getTextEditorContents ("name").trim().toStdString();
                    if (next.empty()) return;
                    auto before = studio.project();
                    for (auto& g : studio.project().routingView.groups)
                        if (g.id == groupId)
                            g.name = next;
                    studio.commitRoutingLayout (std::move (before), "Rename visual group");
                }), true);
            });
            menu.addItem ("Lock group", true, locked, [this, groupId]
            {
                auto before = studio.project();
                for (auto& g : studio.project().routingView.groups)
                    if (g.id == groupId)
                        g.locked = ! g.locked;
                studio.commitRoutingLayout (std::move (before), "Toggle visual group lock");
            });
            menu.addItem ("Fit group", [this, groupId] { fitGroup (groupId); });
            menu.addSeparator();
            menu.addItem ("Ungroup (keep positions)", [this, groupId]
            {
                auto before = studio.project();
                auto& song = studio.project();
                for (auto& ch : song.mixer)
                    if (ch.routingLayout.visualGroupId == groupId)
                        ch.routingLayout.visualGroupId.clear();
                song.routingView.groups.erase (
                    std::remove_if (song.routingView.groups.begin(), song.routingView.groups.end(),
                                    [&] (const model::RoutingVisualGroup& g) { return g.id == groupId; }),
                    song.routingView.groups.end());
                studio.commitRoutingLayout (std::move (before), "Ungroup visual group");
            });
            menu.addItem ("Return members to Auto layout", [this, groupId]
            {
                auto before = studio.project();
                auto& song = studio.project();
                for (auto& ch : song.mixer)
                    if (ch.routingLayout.visualGroupId == groupId)
                    {
                        ch.routingLayout.visualGroupId.clear();
                        ch.routingLayout.placed = false;
                        ch.routingLayout.manualPin = false;
                        ch.routingLayout.locked = false;
                        ch.graphX = ch.graphY = -1.0f;
                    }
                song.routingView.groups.erase (
                    std::remove_if (song.routingView.groups.begin(), song.routingView.groups.end(),
                                    [&] (const model::RoutingVisualGroup& g) { return g.id == groupId; }),
                    song.routingView.groups.end());
                studio.commitRoutingLayout (std::move (before), "Return visual group to Auto");
            });
            showMenu (menu);
        }

        void showNodeMenu (int id)
        {
            juce::PopupMenu menu;
            const auto& song = studio.project();

            // Destination (Master / Hardware Output Pair) menu (WS-05)
            if (isDevice (id))
            {
                menu.addSectionHeader (channelName (song, id));
                const bool attached = isDestinationAttached (id);
                menu.addItem (attached ? "Detach from Outputs Rack" : "Reattach to Outputs Rack", [this, id] { toggleDestinationAttach (id); });
                menu.addItem ("Lock position", true, isNodeLocked (id), [this, id] { toggleDestinationLock (id); });
                showMenu (menu);
                return;
            }

            const auto list = selectedChannels();
            if (list.size() > 1)
            {
                menu.addSectionHeader (juce::String (list.size()) + " channels");
                menu.addItem ("Route to a new group (Ctrl+G)", [this] { groupSelection(); });
                menu.addItem ("Create visual group...", [this] { promptCreateVisualGroup(); });
                menu.addSeparator();
                juce::PopupMenu sendTo;
                for (int c = 1; c < static_cast<int> (song.mixer.size()); ++c)
                {
                    int accepting = 0;
                    for (const auto s : list)
                        if (s != c && cachedReachability.canSendTo (song, s, c))
                            ++accepting;
                    sendTo.addItem (juce::String (c) + "  " + channelName (song, c)
                                    + (accepting > 0 && accepting < static_cast<int> (list.size()) ? " (" + juce::String (accepting) + ")" : juce::String()),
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
                menu.addItem ("Return selection to Auto layout", [this, list]
                {
                    auto before = studio.project();
                    for (const auto c : list)
                    {
                        auto& mc = studio.project().mixer[static_cast<size_t> (c)];
                        mc.routingLayout.placed = false;
                        mc.routingLayout.manualPin = false;
                        mc.routingLayout.locked = false;
                        mc.routingLayout.visualGroupId.clear();
                        mc.graphX = mc.graphY = -1.0f;
                    }
                    studio.commitRoutingLayout (std::move (before), "Return selection to Auto");
                });
                menu.addItem ("Delete the buses nothing plays through", [this] { deleteSelectedBuses(); });
                showMenu (menu);
                return;
            }

            menu.addSectionHeader (channelName (song, id));
            if (id == 0)
            {
                const bool attached = isDestinationAttached (0);
                menu.addItem (attached ? "Detach from Outputs Rack" : "Reattach to Outputs Rack", [this] { toggleDestinationAttach (0); });
                menu.addItem ("Lock position", true, isNodeLocked (0), [this] { toggleDestinationLock (0); });
                menu.addSeparator();
            }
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
                menu.addSeparator();
                menu.addItem ("Lock position", true, m.routingLayout.locked, [this, id]
                {
                    auto before = studio.project();
                    auto& rl = studio.project().mixer[static_cast<size_t> (id)].routingLayout;
                    rl.locked = ! rl.locked;
                    studio.commitRoutingLayout (std::move (before), rl.locked ? "Lock node position" : "Unlock node position");
                });
                menu.addItem ("Return to Auto layout", [this, id]
                {
                    auto before = studio.project();
                    auto& mc = studio.project().mixer[static_cast<size_t> (id)];
                    mc.routingLayout.placed = false;
                    mc.routingLayout.manualPin = false;
                    mc.routingLayout.locked = false;
                    mc.routingLayout.visualGroupId.clear();
                    mc.graphX = mc.graphY = -1.0f;
                    studio.commitRoutingLayout (std::move (before), "Return node to Auto");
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
            menu.addItem ("Use available space (Arrange)", [this] { arrangeUnlocked (false); });
            menu.addItem ("Arrange unlocked (keep manual pins)", [this] { arrangeUnlocked (true); });
            menu.addItem ("Fit all", [this] { fitAll(); });
            if (! selection.empty())
                menu.addItem ("Fit selection", [this] { fitSelection(); });
            showMenu (menu);
        }

        RoutingView& owner;
        Studio& studio;
        LevelTyper typer;

        // Cached topology & geometry (CPU-04)
        bool topologyDirty = true, geometryDirty = true;
        model::MixGraph cachedMixGraph;
        model::RoutingReachability cachedReachability;
        std::set<std::pair<int, int>> cachedAutomatedSends;
        std::vector<int> cachedColumns;
        std::vector<int> cachedDevicePairs;
        std::vector<bool> cachedHasKeyJack;
        std::vector<juce::String> cachedDescriptions;

        std::vector<Node> nodes;
        std::vector<Cable> cables;
        std::vector<VisualGroupRender> visualGroups;
        std::vector<RoleFrameRender> roleFrames;
        bool hasRackFrame = false;
        juce::Rectangle<float> rackWorld, rackHeaderWorld;

        std::vector<int> selection;
        std::vector<float> levels;
        std::map<int, juce::Point<float>> moveStart;
        float zoom = 1.0f;
        juce::Point<float> pan { 0.0f, 0.0f }, panStart, downPos, dragPos, boxStart, boxEnd, patchStart, dragGroupStart;
        Mode mode = Mode::none;
        CableKind patchKind = CableKind::output;
        int patchFrom = -1, hoverTarget = -1, activeCable = -1, selectedCable = -1, hoverCable = -1, hoverLabel = -1, hoverNode = -1;
        bool dragged = false, fitted = false, draggingRack = false;
        std::string dragGroupId;
        int lastSongGeneration = -1;
        model::Project levelBefore;
        float levelStart = 0.0f;
        juce::uint32 lastWheel = 0;
        std::pair<int, int> wheelSendKey { -1, -1 };
        int wheelSongGen = -1;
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
            cachedMixGraph = song.mixGraph();
            cachedReachability.build (song, cachedMixGraph);
            cachedAutomatedSends = findAutomatedSends (song);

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

        void dispatchMatrixWheelAt (int row, int sendTargetChannel, float deltaY, juce::ModifierKeys mods)
        {
            if (row <= 0 || row > rows || sendTargetChannel <= 0 || sendTargetChannel > rows)
                return;
            juce::MouseWheelDetails w {};
            w.deltaY = deltaY;
            handleWheelOnCell ({ row, sendTargetChannel, true }, w, mods);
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
            const auto clip = g.getClipBounds();
            const auto hover = lastHover;

            // Clip visible row/column spans so 125x125 Matrix only paints what is on screen!
            const int firstRow = std::clamp ((clip.getY() - headerHeight) / rowHeight + 1, 1, rows);
            const int lastRow = std::clamp ((clip.getBottom() - headerHeight) / rowHeight + 1, 1, rows);
            const int outCount = static_cast<int> (outputColumns.size());
            const int firstOutCol = std::clamp ((clip.getX() - rowHeaderWidth) / cell, 0, std::max (0, outCount - 1));
            const int lastOutCol = std::clamp ((clip.getRight() - rowHeaderWidth) / cell, 0, std::max (0, outCount - 1));
            const int sendOriginX = sendX (1);
            const int firstSendCol = std::clamp ((clip.getX() - sendOriginX) / cell + 1, 1, rows);
            const int lastSendCol = std::clamp ((clip.getRight() - sendOriginX) / cell + 1, 1, rows);

            if (clip.getY() < headerHeight)
            {
                g.setFont (font (type::caption, Weight::semibold));
                g.setColour (colour::textFaint);
                g.drawText ("OUTPUT", outputX (0), space::sm, outCount * cell, 14, juce::Justification::centredLeft);
                g.drawText ("SEND TO", sendOriginX, space::sm, rows * cell, 14, juce::Justification::centredLeft);
                g.setFont (monoFont (type::caption));
                for (int i = firstOutCol; i <= lastOutCol && i < outCount; ++i)
                {
                    const auto col = outputColumns[static_cast<size_t> (i)];
                    const auto label = col == 0 ? juce::String ("M") : col == noneColumn ? juce::String ("off")
                                     : isDevice (col) ? juce::String (pairOf (col) * 2 - 1) + "/" + juce::String (pairOf (col) * 2)
                                                      : juce::String (col);
                    g.setColour (hover.column == i && ! hover.send ? colour::text : colour::textDim);
                    g.drawText (label, outputX (i), headerHeight - 22, cell, 18, juce::Justification::centred);
                }
                for (int c = firstSendCol; c <= lastSendCol; ++c)
                {
                    g.setColour (hover.column == c && hover.send ? colour::text : colour::textDim);
                    g.drawText (juce::String (c), sendX (c), headerHeight - 22, cell, 18, juce::Justification::centred);
                }
                g.setColour (colour::hairline);
                g.fillRect (clip.getX(), headerHeight - 1, clip.getWidth(), 1);
            }

            const bool paintHeaders = clip.getX() < rowHeaderWidth;
            const bool paintOutArea = clip.getRight() > outputX (0) && clip.getX() < outputX (outCount);
            const bool paintSendArea = clip.getRight() > sendOriginX;

            for (int r = firstRow; r <= lastRow; ++r)
            {
                const auto y = rowY (r);
                const auto& m = song.mixer[static_cast<size_t> (r)];
                if (hover.row == r)
                {
                    g.setColour (colour::control.withAlpha (0.35f));
                    g.fillRect (clip.getX(), y, clip.getWidth(), rowHeight);
                }
                if (paintHeaders)
                {
                    auto header = juce::Rectangle<int> (space::md, y, rowHeaderWidth - space::lg, rowHeight);
                    g.setFont (monoFont (type::caption));
                    g.setColour (colour::textDim);
                    g.drawText (juce::String (r), header.removeFromLeft (22), juce::Justification::centredLeft);
                    const bool audible = r < static_cast<int> (cachedMixGraph.audible.size()) && cachedMixGraph.audible[static_cast<size_t> (r)];
                    g.setColour (audible ? colour::text : colour::textFaint);
                    g.setFont (font (type::label, Weight::medium));
                    g.drawText (channelName (song, r), header, juce::Justification::centredLeft, true);
                }
                if (paintOutArea)
                    for (int i = firstOutCol; i <= lastOutCol && i < outCount; ++i)
                        paintOutputCell (g, r, i, m, hover);
                if (paintSendArea)
                    for (int c = firstSendCol; c <= lastSendCol; ++c)
                        paintSendCell (g, r, c, m, hover);

                g.setColour (colour::hairline);
                g.fillRect (clip.getX(), y + rowHeight - 1, clip.getWidth(), 1);
            }
            const int divX = sendOriginX - groupGap / 2;
            if (divX >= clip.getX() && divX <= clip.getRight())
            {
                g.setColour (colour::line);
                g.fillRect (divX, space::sm, 1, getHeight() - space::lg);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            updateHover (hit (e.getPosition()));
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            updateHover ({});
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto h = hit (e.getPosition());
            dragging = false;
            moved = false;
            if (h.row <= 0)
                return;
            const auto& song = studio.project();
            if (! h.send)
            {
                if (h.column < 0 || h.column >= static_cast<int> (outputColumns.size()))
                    return;
                const auto col = outputColumns[static_cast<size_t> (h.column)];
                const auto r = h.row;
                if (col == noneColumn)
                    apply (studio, [=] (model::Project& p) { return model::routing::setDirectOut (p, r, -1); });
                else if (isDevice (col))
                    apply (studio, [=] (model::Project& p) { return model::routing::setDirectOut (p, r, pairOf (col)); });
                else
                    apply (studio, [=] (model::Project& p) { return model::routing::setOutput (p, r, col); }, refusalFast (song, r, col, false, &cachedReachability));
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
                dragTarget = h.column;
                dragIndex = index;
                dragStartLevel = song.mixer[static_cast<size_t> (h.row)].sends[static_cast<size_t> (index)].level;
                dragBefore = song;
                return;
            }
            const auto r = h.row, c = h.column;
            apply (studio, [=] (model::Project& p) { return model::routing::addSend (p, r, c, juce::Decibels::decibelsToGain (-6.0f)); },
                   refusalFast (song, r, c, true, &cachedReachability));
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging || std::abs (e.getDistanceFromDragStartY()) < 3)
                return;
            moved = true;
            const float nextGain = stepDb (dragStartLevel, -static_cast<float> (e.getDistanceFromDragStartY()) / 4.0f * (e.mods.isShiftDown() ? 0.1f : 0.5f));
            studio.setLiveSendLevel (dragRow, dragTarget, nextGain);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging && moved)
                studio.checkpointFrom (std::move (dragBefore));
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
            if (! handleWheelOnCell (h, w, e.mods))
                Component::mouseWheelMove (e, w);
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
                if (h.column >= static_cast<int> (outputColumns.size()))
                    return {};
                const auto col = outputColumns[static_cast<size_t> (h.column)];
                if (col == noneColumn)
                    return "Click: " + from + " goes nowhere (silent)";
                const auto why = isDevice (col) ? juce::String() : refusalFast (song, h.row, col, false, &cachedReachability);
                return why.isNotEmpty() ? from + juce::String::fromUTF8 (" \xe2\x86\x92 ") + channelName (song, col) + ": " + why
                                        : "Click: " + from + " outputs to " + channelName (song, col);
            }
            const auto index = sendIndex (h.row, h.column);
            if (index >= 0)
            {
                const auto& sd = song.mixer[static_cast<size_t> (h.row)].sends[static_cast<size_t> (index)];
                return formatSendTooltip (song, h.row, sd, cachedAutomatedSends.count ({ h.row, h.column }) > 0);
            }
            const auto why = refusalFast (song, h.row, h.column, true, &cachedReachability);
            return why.isNotEmpty() ? why : "Click: send " + from + " to " + channelName (song, h.column) + " at -6 dB";
        }

    private:
        static constexpr int rowHeaderWidth = 180, cell = 38, rowHeight = 30, headerHeight = 52, groupGap = 24;
        static constexpr int noneColumn = -1;

        struct Hit
        {
            int row = -1, column = -1;
            bool send = false;
            bool operator== (const Hit&) const noexcept = default;
        };

        bool handleWheelOnCell (const Hit& h, const juce::MouseWheelDetails& w, juce::ModifierKeys mods)
        {
            const auto index = h.send && h.row > 0 ? sendIndex (h.row, h.column) : -1;
            if (index < 0)
                return false;
            // Ignore pure horizontal scroll so horizontal viewport trackpad panning does not edit send gain
            if (std::abs (w.deltaY) < 1.0e-5f)
                return false;
            const auto now = juce::Time::getMillisecondCounter();
            // Distinct (row, target) pair key — fixes legacy h.row * 100 + h.column collision (1,105) vs (2,5)!
            const std::pair<int, int> cellKey { h.row, h.column };
            if (now - lastWheel > 700 || wheelCellKey != cellKey || wheelSongGen != studio.songGeneration())
                studio.checkpoint();
            lastWheel = now;
            wheelCellKey = cellKey;
            wheelSongGen = studio.songGeneration();
            const auto& s = studio.project().mixer[static_cast<size_t> (h.row)].sends[static_cast<size_t> (index)];
            const float nextGain = stepDb (s.level, (w.deltaY > 0.0f ? 1.0f : -1.0f) * (mods.isShiftDown() ? 0.1f : 1.0f));
            studio.setLiveSendLevel (h.row, h.column, nextGain);
            repaint (cellBounds (h.row, sendX (h.column)));
            return true;
        }

        void updateHover (Hit next)
        {
            if (next == lastHover)
                return;
            auto repaintHit = [this] (const Hit& h)
            {
                if (h.row > 0)
                    repaint (0, rowY (h.row), getWidth(), rowHeight);
                if (h.column >= 0)
                {
                    const int x = h.send ? sendX (h.column) : outputX (h.column);
                    repaint (x, 0, cell, headerHeight);
                }
            };
            const auto prev = lastHover;
            lastHover = next;
            repaintHit (prev);
            repaintHit (next);
        }

        [[nodiscard]] int outputX (int index) const noexcept { return rowHeaderWidth + index * cell; }
        [[nodiscard]] int sendX (int channel) const noexcept { return rowHeaderWidth + static_cast<int> (outputColumns.size()) * cell + groupGap + (channel - 1) * cell; }
        [[nodiscard]] static int rowY (int row) noexcept { return headerHeight + (row - 1) * rowHeight; }
        [[nodiscard]] static juce::Rectangle<int> cellBounds (int row, int x) noexcept { return { x, rowY (row), cell, rowHeight }; }

        [[nodiscard]] Hit hit (juce::Point<int> p) const noexcept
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

        [[nodiscard]] int sendIndex (int row, int target) const noexcept
        {
            if (row <= 0 || row >= static_cast<int> (studio.project().mixer.size()))
                return -1;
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
            // O(1) reachability check — ZERO Project copies! (CPU-01)
            const bool valid = col == noneColumn || isDevice (col) || cachedReachability.canOutputTo (row, col);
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
                    const bool automated = cachedAutomatedSends.count ({ row, target }) > 0;
                    const bool staticZero = ! s.muted && ! automated && s.level <= 0.0f;
                    g.setColour (s.muted || staticZero ? colour::control : colour::accentSoft);
                    g.fillRoundedRectangle (box, size::radiusSmall);
                    if (hovered || automated)
                    {
                        g.setColour (hovered ? colour::accent : colour::accent.withAlpha (0.55f));
                        g.drawRoundedRectangle (box.reduced (0.5f), size::radiusSmall, 1.0f);
                    }
                    g.setColour (s.muted || staticZero ? colour::textFaint : colour::text);
                    g.setFont (monoFont (type::caption));
                    g.drawText (formatSendDbCompact (s.level), box, juce::Justification::centred, false);
                    return;
                }
            if (hovered && cachedReachability.canSendTo (studio.project(), row, target))
            {
                g.setColour (colour::textDim);
                g.drawRoundedRectangle (box.reduced (0.5f), size::radiusSmall, 1.0f);
                g.setFont (font (type::label, Weight::medium));
                g.drawText ("+", box, juce::Justification::centred, false);
            }
        }

        Studio& studio;
        LevelTyper typer;
        model::MixGraph cachedMixGraph;
        model::RoutingReachability cachedReachability;
        std::set<std::pair<int, int>> cachedAutomatedSends;
        std::vector<int> outputColumns;
        int rows = 0;
        Hit lastHover {};
        bool dragging = false, moved = false;
        int dragRow = -1, dragTarget = -1, dragIndex = -1;
        float dragStartLevel = 0.0f;
        model::Project dragBefore;
        juce::uint32 lastWheel = 0;
        std::pair<int, int> wheelCellKey { -1, -1 };
        int wheelSongGen = -1;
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
        lanesPanel = std::make_unique<lanes::LanesView> (studio);
        addChildComponent (*lanesPanel);
        {
            lanes::Hooks h;   // Lanes edits with the same code as Graph and Matrix
            h.apply = [this] (const std::function<bool (model::Project&)>& edit, const juce::String& refused) { return apply (studio, edit, refused); };
            h.addNewBusItems = [this] (juce::PopupMenu& menu, std::function<bool (model::Project&, int)> then) { addNewBusItems (menu, studio, std::move (then)); };
            h.refusals = [this] (int from, bool send)
            {
                const auto& song = studio.project();
                model::RoutingReachability reach;
                reach.build (song, song.mixGraph());
                std::vector<juce::String> why;
                for (int to = 0; to < static_cast<int> (song.mixer.size()); ++to)
                    why.push_back (refusalFast (song, from, to, send, &reach));
                return why;
            };
            h.devicePairs = [this] { return devicePairs (studio); };
            h.stepDb = [] (float gain, float db) { return stepDb (gain, db); };
            h.typeLevel = [typer = std::make_shared<LevelTyper> (*lanesPanel)] (juce::Rectangle<int> box, float gain, std::function<void (float)> done) { typer->open (box, gain, std::move (done)); };
            h.openStrip = [this] (int channel) { FloatingStrip::show (studio, channel); };
            h.showInMixer = [this] (int channel) { if (onShowInMixer) onShowInMixer (channel); };
            lanesPanel->editor().setHooks (std::move (h));
        }

        modeSwitch.setSelected (1);
        modeSwitch.onChange = [this] (int index) { if (index == 0) showLanes(); else setMatrixMode (index == 2); };
        addAndMakeVisible (modeSwitch);

        for (auto* b : { &roleGroupButton, &layoutButton, &labelsButton, &fitButton, &busButton, &overflowButton, &maximizeButton })
        {
            b->setFlat (true);
            addAndMakeVisible (*b);
        }
        roleGroupButton.setClickingTogglesState (true);
        roleGroupButton.setLabel ("Roles");
        layoutButton.setLabel ("Arrange");
        labelsButton.setLabel ("Labels");
        fitButton.setLabel ("Fit");
        busButton.setLabel ("Bus");
        overflowButton.setLabel ("More");
        maximizeButton.setLabel ("Maximize");
        overflowButton.setVisible (false);

        roleGroupButton.onClick = [this] { setGroupByRole (roleGroupButton.getToggleState()); };
        layoutButton.onClick = [this] { showArrangeMenu (&layoutButton); };
        labelsButton.onClick = [this] { showLabelsMenu (&labelsButton); };
        fitButton.onClick = [this] { showFitMenu (&fitButton); };
        overflowButton.onClick = [this] { showOverflowMenu (&overflowButton); };
        busButton.onClick = [this]
        {
            juce::PopupMenu menu;
            addNewBusItems (menu, studio, nullptr);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&busButton));
        };
        maximizeButton.onClick = [this]
        {
            if (onToggleMaximize)
                onToggleMaximize (! maximized);
        };

        studio.addListener (this);
        syncToolbarState();
        startTimerHz (24);
    }

    RoutingView::~RoutingView()
    {
        studio.removeListener (this);
    }

    /** Which of the three panels shows. Never touches the song. */
    void RoutingView::setPanel (bool showLanesPanel, bool showMatrix)
    {
        lanesMode = showLanesPanel;
        modeSwitch.setSelected (showLanesPanel ? 0 : showMatrix ? 2 : 1);
        lanesPanel->setVisible (showLanesPanel);
        graph->setVisible (! showLanesPanel && ! showMatrix);
        matrixViewport.setVisible (! showLanesPanel && showMatrix);
    }

    void RoutingView::showLanes()
    {
        lastLoadedSongGen = studio.songGeneration();   // chosen for this song: its next edit must not undo it
        if (lanesMode)
            return;
        if (matrixViewport.isVisible())
            matrixScrollLeft = matrixViewport.getViewPosition();
        setPanel (true, false);
        syncToolbarState();
        resized();
        lanesPanel->refresh();
    }

    bool RoutingView::refuseInLanes (const char* what)
    {
        if (lanesMode)
            studio.setMessage (juce::String (what) + " works in Graph. Lanes lays itself out.");
        return lanesMode;
    }

    void RoutingView::setMatrixMode (bool on)
    {
        lastLoadedSongGen = studio.songGeneration();
        auto rv = studio.project().routingView;
        const auto left = std::exchange (matrixScrollLeft, std::nullopt);
        if (rv.matrixMode != on)
        {
            if (! on && (matrixViewport.isVisible() || left))
            {
                const auto at = left.value_or (matrixViewport.getViewPosition());
                rv.matrixScrollX = at.x;
                rv.matrixScrollY = at.y;
            }
            rv.matrixMode = on;
            studio.updateRoutingViewState (rv);
        }
        setPanel (false, on);
        syncToolbarState();
        resized();
        if (on)
        {
            matrix->refresh();
            matrixViewport.setViewPosition (left.value_or (juce::Point<int> (rv.matrixScrollX, rv.matrixScrollY)));
        }
        else
        {
            graph->refresh();
        }
    }

    bool RoutingView::isMatrixMode() const noexcept
    {
        return matrixViewport.isVisible();
    }

    void RoutingView::autoLayout()
    {
        arrangeLayout (false);
    }

    void RoutingView::arrangeLayout (bool respectManualPins)
    {
        if (refuseInLanes ("Arrange"))
            return;
        graph->arrangeUnlocked (respectManualPins);
    }

    void RoutingView::tidyLayout()
    {
        if (! refuseInLanes ("Arrange"))
            graph->tidyLeftToRight();
    }

    void RoutingView::resetLayoutConfirmed()
    {
        auto before = studio.project();
        model::resetRoutingPositions (studio.project());
        studio.commitRoutingLayout (std::move (before), "Reset routing layout");
        graph->fitAll();
    }

    void RoutingView::setLabelMode (model::RoutingLabelMode mode)
    {
        auto rv = studio.project().routingView;
        if (rv.labelMode == mode)
            return;
        rv.labelMode = mode;
        studio.updateRoutingViewState (rv);
        syncToolbarState();
        graph->refreshLayoutOnly();
    }

    model::RoutingLabelMode RoutingView::labelMode() const noexcept
    {
        return studio.project().routingView.labelMode;
    }

    void RoutingView::setGroupByRole (bool on)
    {
        auto rv = studio.project().routingView;
        if (rv.groupByRole != on)
        {
            rv.groupByRole = on;
            studio.updateRoutingViewState (rv);
        }
        syncToolbarState();
        graph->refreshLayoutOnly();
    }

    bool RoutingView::isGroupByRole() const noexcept
    {
        return studio.project().routingView.groupByRole;
    }

    void RoutingView::fitAll() { if (! refuseInLanes ("Fit")) graph->fitAll(); }
    void RoutingView::fitSelection() { if (! refuseInLanes ("Fit")) graph->fitSelection(); }
    void RoutingView::fitGroup (const std::string& groupId) { graph->fitGroup (groupId); }
    float RoutingView::currentZoom() const noexcept { return graph->currentZoom(); }

    bool RoutingView::createVisualGroupFromSelection (const juce::String& name)
    {
        if (refuseInLanes ("Grouping"))
            return false;
        return graph->createVisualGroupFromSelection (name);
    }

    bool RoutingView::toggleVisualGroupCollapsed (const std::string& groupId)
    {
        return graph->toggleVisualGroupCollapsed (groupId);
    }

    bool RoutingView::collapseAllVisualGroups (bool collapsed)
    {
        return graph->collapseAllVisualGroups (collapsed);
    }

    void RoutingView::setMaximized (bool on)
    {
        if (maximized == on)
            return;
        maximized = on;
        maximizeButton.setLabel (maximized ? "Restore" : "Maximize");
        maximizeButton.setToggleState (maximized, juce::dontSendNotification);
        resized();
    }

    void RoutingView::refreshNow()
    {
        if (lanesMode)
            lanesPanel->refresh();
        else if (graph->isVisible())
            graph->refresh();
        else
            matrix->refresh();
    }

    int RoutingView::visibleSendBadgeCount() const { return graph->visibleSendBadgeCount(); }
    juce::Rectangle<float> RoutingView::sendBadgeBounds (int fromChannel, int toChannel) const { return graph->sendBadgeBounds (fromChannel, toChannel); }
    juce::Rectangle<float> RoutingView::nodeScreenBounds (int nodeId) const { return graph->nodeScreenBounds (nodeId); }
    juce::Point<float> RoutingView::nodeWorldPosition (int nodeId) const { return graph->nodeWorldPosition (nodeId); }
    juce::Rectangle<float> RoutingView::outputRackHeaderBounds() const { return graph->outputRackHeaderBounds(); }
    void RoutingView::setSelectedNodesForTest (const std::vector<int>& nodeIds) { graph->setSelectedNodesForTest (nodeIds); }
    void RoutingView::dispatchWheelAt (juce::Point<float> graphLocalPos, float deltaY, float deltaX, juce::ModifierKeys mods) { graph->dispatchWheelAt (graphLocalPos, deltaY, deltaX, mods); }
    void RoutingView::dispatchMatrixWheelAt (int row, int sendTargetChannel, float deltaY, juce::ModifierKeys mods) { matrix->dispatchMatrixWheelAt (row, sendTargetChannel, deltaY, mods); }
    void RoutingView::startAndCommitNodeMove (int nodeId, juce::Point<float> worldDelta) { graph->startAndCommitNodeMove (nodeId, worldDelta); }
    void RoutingView::startAndCommitRackMove (juce::Point<float> worldDelta) { graph->startAndCommitRackMove (worldDelta); }
    void RoutingView::simulateSendDrag (int fromChannel, int toChannel, float newLevel, bool finish) { graph->simulateSendDrag (fromChannel, toChannel, newLevel, finish); }

    void RoutingView::syncToolbarState()
    {
        const auto& rv = studio.project().routingView;
        roleGroupButton.setToggleState (rv.groupByRole, juce::dontSendNotification);
        const char* lbl = rv.labelMode == model::RoutingLabelMode::always ? "Labels: All"
                        : rv.labelMode == model::RoutingLabelMode::onFocus ? "Labels: Focus"
                        : "Labels";
        labelsButton.setLabel (lbl);
        maximizeButton.setLabel (maximized ? "Restore" : "Maximize");
    }

    void RoutingView::showArrangeMenu (juce::Component* target)
    {
        juce::PopupMenu menu;
        menu.addItem ("Tidy left to right", [this] { tidyLayout(); });
        menu.addItem ("Use available space", [this] { arrangeLayout (false); });
        menu.addItem ("Arrange unlocked (keep pins)", [this] { arrangeLayout (true); });
        menu.addSeparator();
        menu.addItem ("Reset layout...", [this] { promptResetLayout(); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
    }

    void RoutingView::showLabelsMenu (juce::Component* target)
    {
        const auto cur = studio.project().routingView.labelMode;
        juce::PopupMenu menu;
        menu.addSectionHeader ("Send level badges");
        menu.addItem ("Auto (smart)", true, cur == model::RoutingLabelMode::autoSmart, [this] { setLabelMode (model::RoutingLabelMode::autoSmart); });
        menu.addItem ("Always", true, cur == model::RoutingLabelMode::always, [this] { setLabelMode (model::RoutingLabelMode::always); });
        menu.addItem ("On focus", true, cur == model::RoutingLabelMode::onFocus, [this] { setLabelMode (model::RoutingLabelMode::onFocus); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
    }

    void RoutingView::showFitMenu (juce::Component* target)
    {
        juce::PopupMenu menu;
        menu.addItem ("Fit all", [this] { fitAll(); });
        menu.addItem ("Fit selection", [this] { fitSelection(); });
        const auto& groups = studio.project().routingView.groups;
        bool hasManual = false;
        for (const auto& g : groups)
            if (! g.isAutoFamily)
            {
                if (! hasManual)
                {
                    menu.addSeparator();
                    menu.addSectionHeader ("Fit visual group");
                    hasManual = true;
                }
                menu.addItem (juce::String::fromUTF8 (g.name.c_str()), [this, id = g.id] { fitGroup (id); });
            }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
    }

    void RoutingView::showOverflowMenu (juce::Component* target)
    {
        juce::PopupMenu menu;
        const auto& rv = studio.project().routingView;
        menu.addItem ("Group by role", true, rv.groupByRole, [this] { setGroupByRole (! isGroupByRole()); });
        menu.addSeparator();
        menu.addItem ("Arrange: Tidy left to right", [this] { tidyLayout(); });
        menu.addItem ("Arrange: Use available space", [this] { arrangeLayout (false); });
        menu.addItem ("Arrange: Unlocked only", [this] { arrangeLayout (true); });
        menu.addItem ("Reset layout...", [this] { promptResetLayout(); });
        menu.addSeparator();
        menu.addItem ("Labels: Auto", true, rv.labelMode == model::RoutingLabelMode::autoSmart, [this] { setLabelMode (model::RoutingLabelMode::autoSmart); });
        menu.addItem ("Labels: Always", true, rv.labelMode == model::RoutingLabelMode::always, [this] { setLabelMode (model::RoutingLabelMode::always); });
        menu.addItem ("Labels: On focus", true, rv.labelMode == model::RoutingLabelMode::onFocus, [this] { setLabelMode (model::RoutingLabelMode::onFocus); });
        menu.addSeparator();
        menu.addItem ("Fit all", [this] { fitAll(); });
        menu.addItem ("Fit selection", [this] { fitSelection(); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
    }

    void RoutingView::promptResetLayout()
    {
        auto* w = new juce::AlertWindow ("Reset routing layout",
                                         "Clear saved node positions, pins, locks and Outputs Rack placement? Audio routing and mixer roles are not affected.",
                                         juce::MessageBoxIconType::QuestionIcon);
        w->addButton ("Reset layout", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([this] (int result)
        {
            if (result == 1)
                resetLayoutConfirmed();
        }), true);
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

        const bool inGraph = ! lanesMode && ! matrixViewport.isVisible();
        const int avail = bar.getWidth();

        // Always keep Maximize / Restore and Lanes / Graph / Matrix visible (never clip Restore when narrow!)
        const int maxW = maximized ? 82 : 90;
        maximizeButton.setVisible (true);
        maximizeButton.setBounds (bar.removeFromRight (maxW));
        bar.removeFromRight (space::xs);

        const bool compact = inGraph && avail < 640;
        if (inGraph && ! compact)
        {
            overflowButton.setVisible (false);
            busButton.setVisible (true);
            fitButton.setVisible (true);
            labelsButton.setVisible (true);
            layoutButton.setVisible (true);
            roleGroupButton.setVisible (true);

            busButton.setBounds (bar.removeFromRight (60));
            bar.removeFromRight (space::xs);
            fitButton.setBounds (bar.removeFromRight (54));
            bar.removeFromRight (space::xs);
            labelsButton.setBounds (bar.removeFromRight (96));
            bar.removeFromRight (space::xs);
            layoutButton.setBounds (bar.removeFromRight (84));
            bar.removeFromRight (space::xs);
            roleGroupButton.setBounds (bar.removeFromRight (74));
            bar.removeFromRight (space::sm);
        }
        else if (inGraph && compact)
        {
            roleGroupButton.setVisible (false);
            layoutButton.setVisible (false);
            labelsButton.setVisible (false);
            fitButton.setVisible (false);
            busButton.setVisible (true);
            overflowButton.setVisible (true);

            busButton.setBounds (bar.removeFromRight (56));
            bar.removeFromRight (space::xs);
            overflowButton.setBounds (bar.removeFromRight (64));
            bar.removeFromRight (space::xs);
        }
        else
        {
            roleGroupButton.setVisible (false);
            layoutButton.setVisible (false);
            labelsButton.setVisible (false);
            fitButton.setVisible (false);
            overflowButton.setVisible (false);
            busButton.setVisible (true);
            busButton.setBounds (bar.removeFromRight (60));
            bar.removeFromRight (space::sm);
        }

        const int modeW = std::min (240, std::max (110, bar.getWidth()));
        modeSwitch.setCompact (modeW < 186);   // icons with tooltips when three names do not fit
        modeSwitch.setBounds (bar.removeFromRight (modeW));

        lanesPanel->setBounds (r);
        graph->setBounds (r);
        matrixViewport.setBounds (r);
        if (matrixViewport.isVisible())
            matrix->refresh();
    }

    void RoutingView::visibilityChanged()
    {
        if (isShowing())
            projectChanged();
    }

    void RoutingView::projectChanged()
    {
        lanesPanel->editor().songTouched();
        const int gen = studio.songGeneration();
        if (gen != lastLoadedSongGen)
        {
            lastLoadedSongGen = gen;
            matrixScrollLeft.reset();
            lanesPanel->songChanged();
            setPanel (false, studio.project().routingView.matrixMode);
            syncToolbarState();
            resized();
        }
        else
        {
            syncToolbarState();
        }
        if (! isShowing())
            return;
        if (lanesMode)
            lanesPanel->refresh();
        else if (graph->isVisible())
            graph->refresh();
        else
            matrix->refresh();
    }

    void RoutingView::routingLayoutChanged()
    {
        lanesPanel->editor().songTouched();
        syncToolbarState();
        graph->markTopologyDirty();
        if (! isShowing())
            return;
        if (lanesMode)
            lanesPanel->refresh();
        else if (graph->isVisible())
            graph->refreshLayoutOnly();
        else
            matrix->refresh();
    }

    void RoutingView::timerCallback()
    {
        if (! isShowing())
            return;
        if (lanesMode)
            lanesPanel->tick();   // looks for device and plugin changes only: no meters, no idle repaints
        // Matrix has no live meters and NEVER repaints on the 24 Hz timer! (CPU-05)
        if (graph->isVisible())
            graph->updateMeters();
    }
}
