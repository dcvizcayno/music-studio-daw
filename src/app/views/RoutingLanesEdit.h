#pragma once

#include "EffectPicker.h"
#include "RoutingLanesModel.h"
#include "ViewUtils.h"

#include <ms/dsp/Effects.h>
#include <ms/model/Routing.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

/** The edits the Lanes mode of the Routing view offers. Private to RoutingView. Every edit goes through
    the commands Graph, Matrix and the mixer use, and is one undo step; a refused one leaves the song and
    its history alone. Nothing here runs unless the user asks for it. */
namespace ms::app::lanes
{
    /** What RoutingView lends to Lanes, so both use the same code. */
    struct Hooks
    {
        std::function<bool (const std::function<bool (model::Project&)>&, const juce::String& refused)> apply;
        std::function<void (juce::PopupMenu&, std::function<bool (model::Project&, int bus)>)> addNewBusItems;
        /** Per channel, why `from` cannot output to it (or send to it). Empty when it can. */
        std::function<std::vector<juce::String> (int from, bool send)> refusals;
        std::function<std::vector<int>()> devicePairs;
        std::function<float (float gain, float db)> stepDb;
        std::function<void (juce::Rectangle<int> inLanes, float gain, std::function<void (float)>)> typeLevel;
        std::function<void (int channel)> openStrip, showInMixer;
    };

    class Editor
    {
    public:
        /** The song as it was when a menu, box or drag began. Channel and slot numbers read then are only
            good while nothing else has changed the song. */
        struct Token
        {
            int generation = -1, revision = -1;
            [[nodiscard]] bool operator== (const Token&) const = default;
        };

        Editor (Studio& s, juce::Component& v) : studio (s), view (v) {}
        void setHooks (Hooks h) { hooks = std::move (h); }

        /** RoutingView calls this on every change to the song, whoever made it. */
        void songTouched() noexcept { ++revision; }
        [[nodiscard]] Token now() const { return { studio.songGeneration(), revision }; }
        [[nodiscard]] bool current (const Token& t)
        {
            if (t == now()) return true;
            studio.setMessage ("The song changed in the meantime, so nothing was done. Please try again.");
            return false;
        }

        // Commands. Each returns true when the song changed ---------------------------------
        bool setOutput (int channel, int target)
        {
            const auto* m = channelAt (channel);
            if (m == nullptr || (m->directOut == 0 && m->output == target)) return false;
            return apply ([=] (model::Project& p) { return model::routing::setOutput (p, channel, target); }, loop());
        }
        /** Device output pair 2 and up, or -1 for nowhere. */
        bool setDirectOut (int channel, int pair)
        {
            const auto* m = channelAt (channel);
            if (m == nullptr || pair == 0 || m->directOut == pair) return false;
            return apply ([=] (model::Project& p) { return model::routing::setDirectOut (p, channel, pair); });
        }
        bool addSend (int channel, int target)
        {
            return apply ([=] (model::Project& p) { return model::routing::addSend (p, channel, target, juce::Decibels::decibelsToGain (-6.0f)); }, loop());
        }
        /** Keeps the send's level, tap, mute, polarity and automation. */
        bool retargetSend (int channel, int target, int newTarget)
        {
            const auto i = sendIndex (channel, target);
            return i >= 0 && target != newTarget
                && apply ([=] (model::Project& p) { return model::routing::retargetSend (p, channel, i, newTarget); }, loop());
        }
        bool removeSend (int channel, int target)
        {
            const auto i = sendIndex (channel, target);
            return i >= 0 && apply ([=] (model::Project& p)
            {
                auto& sends = p.mixer[static_cast<size_t> (channel)].sends;
                sends.erase (sends.begin() + i);
                p.pruneAutomation();
                return true;
            });
        }
        bool editSend (int channel, int target, const std::function<void (model::Send&)>& change)
        {
            const auto i = sendIndex (channel, target);
            return i >= 0 && apply ([&] (model::Project& p)
            {
                auto& s = p.mixer[static_cast<size_t> (channel)].sends[static_cast<size_t> (i)];
                const auto before = s;
                change (s);
                return ! (s == before);
            });
        }
        bool automateSend (int channel, int target)
        {
            if (sendIndex (channel, target) < 0 || laneFor (channel, target)) return false;
            const bool done = apply ([=] (model::Project& p)
            {
                return p.addAutomationLane (model::AutomationTarget::sendLevel, channel, model::invalidId, {}, target) != model::invalidId;
            }, "This song has no room for another automation lane.");
            if (done) studio.setMessage ("Send automation lane added in the arrangement.");
            return done;
        }
        bool toggleMute (int channel) { return editChannel (channel, 0, [] (model::MixerChannel& m) { m.muted = ! m.muted; }); }
        bool toggleSolo (int channel, bool exclusive = false)
        {
            return channelAt (channel) != nullptr && channel > 0 && apply ([=] (model::Project& p)
            {
                auto& self = p.mixer[static_cast<size_t> (channel)];
                const bool on = ! self.solo;
                if (exclusive)
                    for (auto& m : p.mixer) m.solo = false;
                self.solo = on;
                return true;
            });
        }
        bool rename (int channel, const juce::String& name)
        {
            const auto text = name.trim().toStdString();
            const auto* m = channelAt (channel);
            return m != nullptr && m->name != text && editChannel (channel, 1, [&] (model::MixerChannel& c) { c.name = text; });
        }
        bool deleteBus (int channel)
        {
            return channelAt (channel) != nullptr && apply ([=] (model::Project& p) { return model::routing::removeChannel (p, channel); },
                                                            "Something still plays through this channel, so it was not deleted.");
        }

        bool addEffect (int channel, dsp::EffectType t)
        {
            return apply ([=] (model::Project& p) { return p.addEffect (channel, dsp::toString (t)) != model::invalidId; }, full());
        }
        bool toggleBypass (int channel, model::Id id) { return editEffect (channel, id, [] (auto& fx, int i) { fx[static_cast<size_t> (i)].bypassed = ! fx[static_cast<size_t> (i)].bypassed; return true; }); }
        bool moveEffect (int channel, model::Id id, int by)
        {
            return editEffect (channel, id, [by] (auto& fx, int i)
            {
                const auto to = i + by;
                if (by == 0 || to < 0 || to >= static_cast<int> (fx.size())) return false;
                auto e = std::move (fx[static_cast<size_t> (i)]);
                fx.erase (fx.begin() + i);
                fx.insert (fx.begin() + to, std::move (e));
                return true;
            });
        }
        bool removeEffect (int channel, model::Id id)
        {
            return apply ([=] (model::Project& p)
            {
                const auto i = effectIndex (p, channel, id);
                if (i < 0) return false;
                auto& fx = p.mixer[static_cast<size_t> (channel)].effects;
                fx.erase (fx.begin() + i);
                p.pruneAutomation();   // lanes that drove this effect go with it
                return true;
            });
        }
        /** The FX switch: every insert keeps its own bypass. */
        bool toggleRack (int channel) { return editChannel (channel, 0, [] (model::MixerChannel& m) { m.effectsOn = ! m.effectsOn; }); }

        /** A plugin opens its own window. A built-in effect opens from the mixer strip on top. */
        void openEffect (int channel, model::Id id)
        {
            const auto i = effectIndex (studio.project(), channel, id);
            if (i < 0) return;
            const auto& e = studio.project().mixer[static_cast<size_t> (channel)].effects[static_cast<size_t> (i)];
            if (e.isPlugin())
            {
                const juce::File file (u8 (e.pluginPath));
                showPluginEditor (studio.player().effectPlugin (id), file.getFileNameWithoutExtension(), &studio, file.getFullPathName());
                return;
            }
            if (hooks.openStrip) hooks.openStrip (channel);
            studio.setMessage ("Double-click " + effectName (e) + " on the strip to open it.");
        }

        // Send level by drag and wheel --------------------------------------------------------
        [[nodiscard]] bool isDragging() const noexcept { return drag.has_value(); }
        bool beginLevel (int channel, int target)
        {
            drag.reset();
            const auto i = sendIndex (channel, target);
            if (i < 0) return false;
            const auto level = sendAt (channel, i).level;
            drag = Drag { channel, target, level, level, false, now() };
            return true;
        }
        /** `db` counts from where the drag began. */
        void dragLevel (float db)
        {
            if (! drag) return;
            if (! holding()) { finish(); return; }   // undone, or another song: leave it alone
            if (! std::exchange (drag->moved, true)) touch (true);
            studio.setLiveSendLevel (drag->from, drag->to, hooks.stepDb (drag->start, db));
            if (! drag) return;
            drag->last = sendLevel (drag->from, drag->to);
            drag->token = now();
        }
        void endLevel()
        {
            if (! drag) return;
            const auto d = *drag;
            const bool keep = d.moved && holding() && d.last != d.start;
            if (keep)
            {
                auto before = studio.project();   // the undo step holds this level and nothing else
                before.mixer[static_cast<size_t> (d.from)].sends[static_cast<size_t> (sendIndex (d.from, d.to))].level = d.start;
                studio.checkpointFrom (std::move (before));
            }
            finish();
            if (keep) say (d.from, d.to);
        }
        /** Puts the level back. No undo step. */
        void cancelLevel()
        {
            if (! drag) return;
            if (drag->moved && holding()) studio.setLiveSendLevel (drag->from, drag->to, drag->start);
            finish();
        }
        /** The song it belonged to is gone. */
        void forget() { drag.reset(); wheelFrom = wheelTo = noChannel; }

        /** One undo step for turns of the same send less than 700 ms apart, as in Graph and Matrix. */
        bool wheelLevel (int channel, int target, float db)
        {
            const auto i = drag ? -1 : sendIndex (channel, target);
            if (i < 0) return false;
            const auto next = hooks.stepDb (sendAt (channel, i).level, db);
            if (next == sendAt (channel, i).level) return true;
            const auto t = juce::Time::getMillisecondCounter();
            if (t - wheelTime > 700 || wheelFrom != channel || wheelTo != target || ! (wheelToken == now()))
                studio.checkpoint();
            studio.setLiveSendLevel (channel, target, next);
            say (channel, target);
            wheelTime = t;
            wheelFrom = channel;
            wheelTo = target;
            wheelToken = now();
            return true;
        }

        // Menus -----------------------------------------------------------------------------
        [[nodiscard]] juce::PopupMenu sendMenu (int channel, int target, juce::Rectangle<int> levelBox, bool nested = false)
        {
            juce::PopupMenu menu;
            menu.addSectionHeader (channelName (studio.project(), channel) + arrow() + channelName (studio.project(), target));
            const auto i = sendIndex (channel, target);
            if (i < 0)
            {
                menu.addItem ("Two sends share this target: edit them in the mixer", false, false, nullptr);
                return menu;
            }
            const auto sd = sendAt (channel, i);
            auto change = [this, channel, target] (std::function<void (model::Send&)> f) { return safely ([=, this] { editSend (channel, target, f); }); };
            menu.addItem ("Type a level...", safely ([=, this]
            {
                hooks.typeLevel (levelBox, sd.level, [this, channel, target, token = now()] (float gain)
                {
                    if (current (token)) editSend (channel, target, [gain] (model::Send& s) { s.level = gain; });
                });
            }));
            for (const auto& [text, gain] : { std::pair { "Level 0 dB", 1.0f }, std::pair { "Level -6 dB", juce::Decibels::decibelsToGain (-6.0f) },
                                              std::pair { "Level -12 dB", juce::Decibels::decibelsToGain (-12.0f) }, std::pair { "Level max (+6 dB)", model::Send::maxLevel } })
                menu.addItem (text, change ([g = gain] (model::Send& s) { s.level = g; }));
            menu.addItem (u8 ("Level minimum (\xe2\x88\x92\xe2\x88\x9e dB)"), change ([] (model::Send& s) { s.level = 0.0f; }));
            menu.addSeparator();
            menu.addItem ("Pre-fader", true, sd.preFader, change ([] (model::Send& s) { s.preFader = ! s.preFader; }));
            menu.addItem ("Mute send", true, sd.muted, change ([] (model::Send& s) { s.muted = ! s.muted; }));
            menu.addItem ("Invert polarity", true, sd.inverted, change ([] (model::Send& s) { s.inverted = ! s.inverted; }));
            const bool automated = laneFor (channel, target);
            menu.addItem (automated ? "Send level automated" : "Automate send level", ! automated, automated, safely ([=, this] { automateSend (channel, target); }));
            menu.addSeparator();
            if (! nested) menu.addSubMenu ("Send to instead", targetsMenu (channel, true, target));
            menu.addItem ("Remove send", safely ([=, this] { removeSend (channel, target); }));
            return menu;
        }

        /** Where a channel may output to, or (send) send to. With `replacing`, that send moves there. */
        [[nodiscard]] juce::PopupMenu targetsMenu (int channel, bool send, int replacing = noChannel)
        {
            juce::PopupMenu menu;
            const auto* m = channelAt (channel);
            if (m == nullptr || channel == 0) return menu;
            const auto& p = studio.project();
            auto why = hooks.refusals (channel, send);
            if (replacing != noChannel && m->sends.size() >= static_cast<size_t> (model::MixerChannel::maxSends))
                for (int c = 1; c < static_cast<int> (why.size()); ++c)   // moving a send needs no free slot
                    why[static_cast<size_t> (c)] = c == channel || hasSend (*m, c) || ! model::routing::canOutputTo (p, channel, c) ? "no" : "";
            if (! send)
                menu.addItem ("Master", true, m->output == 0 && m->directOut == 0, safely ([=, this] { setOutput (channel, 0); }));
            for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
                if (c != channel)
                    menu.addItem (twoDigits (c) + "  " + channelName (p, c), why[static_cast<size_t> (c)].isEmpty(), ! send && m->output == c && m->directOut == 0,
                                  safely ([=, this] { if (! send) setOutput (channel, c); else if (replacing == noChannel) addSend (channel, c); else retargetSend (channel, replacing, c); }));
            menu.addSeparator();
            hooks.addNewBusItems (menu, [this, channel, send, replacing, token = now()] (model::Project& song, int bus)
            {
                if (! (token == now())) return false;
                if (! send) return model::routing::setOutput (song, channel, bus);
                if (replacing == noChannel) return model::routing::addSend (song, channel, bus, juce::Decibels::decibelsToGain (-6.0f));
                const auto i = sendIndex (channel, replacing);
                return i >= 0 && model::routing::retargetSend (song, channel, i, bus);
            });
            if (! send)
            {
                menu.addSeparator();
                for (const auto k : hooks.devicePairs())
                    menu.addItem ("Device outputs " + juce::String (k * 2 - 1) + "/" + juce::String (k * 2), true, m->directOut == k, safely ([=, this] { setDirectOut (channel, k); }));
                menu.addItem ("None (silent)", true, m->directOut < 0, safely ([=, this] { setDirectOut (channel, -1); }));
            }
            return menu;
        }

        [[nodiscard]] juce::PopupMenu effectMenu (int channel, model::Id id)
        {
            juce::PopupMenu menu;
            const auto i = effectIndex (studio.project(), channel, id);
            if (i < 0) return menu;
            const auto& fx = channelAt (channel)->effects;
            const auto& e = fx[static_cast<size_t> (i)];
            menu.addSectionHeader (twoDigits (i + 1) + "  " + effectName (e));
            menu.addItem (e.isPlugin() ? "Show plugin window" : "Edit on the mixer strip...", ! e.isRetiredNative(), false, safely ([=, this] { openEffect (channel, id); }));
            menu.addItem (e.bypassed ? "Turn on" : "Bypass", safely ([=, this] { toggleBypass (channel, id); }));
            menu.addItem ("Move earlier", i > 0, false, safely ([=, this] { moveEffect (channel, id, -1); }));
            menu.addItem ("Move later", i + 1 < static_cast<int> (fx.size()), false, safely ([=, this] { moveEffect (channel, id, 1); }));
            menu.addSeparator();
            menu.addItem ("Remove", safely ([=, this] { removeEffect (channel, id); }));
            return menu;
        }

        [[nodiscard]] juce::PopupMenu effectsMenu (int channel, juce::Rectangle<int> anchor)
        {
            juce::PopupMenu menu;
            const auto* m = channelAt (channel);
            if (m == nullptr) return menu;
            const auto count = static_cast<int> (m->effects.size());
            for (int i = 0; i < count; ++i)
            {
                const auto& e = m->effects[static_cast<size_t> (i)];
                menu.addSubMenu (twoDigits (i + 1) + "  " + effectName (e) + (e.bypassed ? " (off)" : ""), effectMenu (channel, e.id));
            }
            if (count > 0) menu.addSeparator();
            menu.addItem ("Add effect (" + juce::String (count) + " of " + juce::String (model::MixerChannel::maxEffects) + " used)...",
                          count < model::MixerChannel::maxEffects, false, safely ([=, this] { pickEffect (channel, anchor); }));
            menu.addItem (m->effectsOn ? "Turn all effects off" : "Turn all effects on", safely ([=, this] { toggleRack (channel); }));
            return menu;
        }

        [[nodiscard]] juce::PopupMenu channelMenu (int channel, juce::Rectangle<int> anchor)
        {
            juce::PopupMenu menu;
            const auto* m = channelAt (channel);
            if (m == nullptr) return menu;
            const auto& p = studio.project();
            menu.addSectionHeader (twoDigits (channel) + "  " + channelName (p, channel));
            if (channel > 0)
            {
                menu.addItem ("Rename...", safely ([=, this] { askName (channel); }));
                menu.addSubMenu ("Output to", targetsMenu (channel, false));
                menu.addSubMenu ("Send to", targetsMenu (channel, true), m->sends.size() < static_cast<size_t> (model::MixerChannel::maxSends));
                juce::PopupMenu sends;
                for (const auto& s : m->sends)
                    sends.addSubMenu (twoDigits (s.target) + "  " + channelName (p, s.target) + "  " + levelText (s.level), sendMenu (channel, s.target, anchor, true));
                menu.addSubMenu ("Its sends", sends, ! m->sends.empty());
            }
            menu.addSubMenu ("Effects", effectsMenu (channel, anchor));
            menu.addSeparator();
            menu.addItem ("Mute", true, m->muted, safely ([=, this] { toggleMute (channel); }));
            if (channel > 0) menu.addItem ("Solo", true, m->solo, safely ([=, this] { toggleSolo (channel); }));
            menu.addSeparator();
            menu.addItem ("Mixer strip on top", safely ([=, this] { if (hooks.openStrip) hooks.openStrip (channel); }));
            menu.addItem ("Show in the mixer", safely ([=, this] { if (hooks.showInMixer) hooks.showInMixer (channel); }));
            if (channel > 0)
            {
                const auto users = model::routing::usersOf (p, channel);
                menu.addSeparator();
                menu.addItem (users == 0 ? juce::String ("Delete bus") : "Delete bus (" + juce::String (users) + " still play through it)", users == 0, false,
                              safely ([=, this] { deleteBus (channel); }));
            }
            return menu;
        }

        /** The Output card of a lane: its choices, then everything about the bus it plays into. */
        [[nodiscard]] juce::PopupMenu outputMenu (int channel, int destination, juce::Rectangle<int> anchor)
        {
            juce::PopupMenu menu;
            if (channelAt (channel) == nullptr) return menu;
            menu.addSectionHeader ("Output of " + channelName (studio.project(), channel));
            menu.addSubMenu ("Output to", targetsMenu (channel, false));
            addChannelSubMenu (menu, destination, anchor);
            return menu;
        }
        void addChannelSubMenu (juce::PopupMenu& menu, int channel, juce::Rectangle<int> anchor)
        {
            if (channelAt (channel) != nullptr)
                menu.addSubMenu (twoDigits (channel) + "  " + channelName (studio.project(), channel), channelMenu (channel, anchor));
        }

        void typeLevel (int channel, int target, juce::Rectangle<int> box)
        {
            const auto i = sendIndex (channel, target);
            if (i < 0) return;
            hooks.typeLevel (box, sendAt (channel, i).level, [this, channel, target, token = now()] (float gain)
            {
                if (current (token)) editSend (channel, target, [gain] (model::Send& s) { s.level = gain; });
            });
        }
        [[nodiscard]] float sendLevel (int channel, int target) const { const auto i = sendIndex (channel, target); return i < 0 ? 0.0f : sendAt (channel, i).level; }

        /** The one send from `channel` to `target`, or -1 when there is none or more than one. */
        [[nodiscard]] int sendIndex (int channel, int target) const
        {
            const auto* m = channel > 0 ? channelAt (channel) : nullptr;
            int found = -1;
            for (size_t i = 0; m != nullptr && i < m->sends.size(); ++i)
                if (m->sends[i].target == target)
                {
                    if (found >= 0) return -1;
                    found = static_cast<int> (i);
                }
            return found;
        }

    private:
        struct Drag
        {
            int from = noChannel, to = noChannel;
            float start = 0.0f, last = 0.0f;
            bool moved = false;
            Token token;
        };
        /** True while the level is still the one this drag set, even if something else (a recorded
            automation pass, a plugin's latency) touched the song meanwhile. An undo ends the drag. */
        [[nodiscard]] bool holding() const
        {
            return drag->token == now()
                || (drag->token.generation == studio.songGeneration() && ! studio.canRedo()
                    && sendIndex (drag->from, drag->to) >= 0 && sendLevel (drag->from, drag->to) == drag->last);
        }
        /** Names the new level in the status bar, which also lets the toolbar show the new undo step. */
        void say (int from, int to)
        {
            const auto& p = studio.project();
            studio.setMessage (channelName (p, from) + arrow() + channelName (p, to) + ": " + levelText (sendLevel (from, to)));
        }

        static juce::String loop() { return "That route would make a loop"; }
        static juce::String full() { return "A channel holds up to " + juce::String (model::MixerChannel::maxEffects) + " effects."; }

        bool apply (const std::function<bool (model::Project&)>& edit, const juce::String& refused = {}) { return hooks.apply && ! drag && hooks.apply (edit, refused); }

        [[nodiscard]] const model::MixerChannel* channelAt (int c) const
        {
            const auto& mixer = studio.project().mixer;
            return c >= 0 && c < static_cast<int> (mixer.size()) ? &mixer[static_cast<size_t> (c)] : nullptr;
        }
        [[nodiscard]] const model::Send& sendAt (int channel, int i) const { return studio.project().mixer[static_cast<size_t> (channel)].sends[static_cast<size_t> (i)]; }
        [[nodiscard]] static bool hasSend (const model::MixerChannel& m, int target)
        {
            return std::any_of (m.sends.begin(), m.sends.end(), [target] (const model::Send& s) { return s.target == target; });
        }
        [[nodiscard]] static int effectIndex (const model::Project& p, int channel, model::Id id)
        {
            if (channel < 0 || channel >= static_cast<int> (p.mixer.size())) return -1;
            const auto& fx = p.mixer[static_cast<size_t> (channel)].effects;
            const auto it = std::find_if (fx.begin(), fx.end(), [id] (const model::Effect& e) { return e.id == id; });
            return it == fx.end() ? -1 : static_cast<int> (it - fx.begin());
        }
        [[nodiscard]] bool laneFor (int channel, int target) const
        {
            return studio.project().findLaneFor (model::AutomationTarget::sendLevel, channel, model::invalidId, {}, target) != nullptr;
        }

        template <typename Fn> bool editChannel (int channel, int first, Fn&& fn)
        {
            return channel >= first && channelAt (channel) != nullptr
                && apply ([&] (model::Project& p) { fn (p.mixer[static_cast<size_t> (channel)]); return true; });
        }
        template <typename Fn> bool editEffect (int channel, model::Id id, Fn&& fn)
        {
            return apply ([&] (model::Project& p)
            {
                const auto i = effectIndex (p, channel, id);
                return i >= 0 && fn (p.mixer[static_cast<size_t> (channel)].effects, i);
            });
        }

        /** Tells Touch and Latch lanes that the level is held, as the mixer's own send drag does. */
        void touch (bool begin) { studio.automationGesture (model::AutomationTarget::sendLevel, drag->from, model::invalidId, {}, begin, drag->to); }
        void finish()
        {
            const auto d = std::exchange (drag, std::nullopt);
            if (d && d->moved && d->token.generation == studio.songGeneration())
                studio.automationGesture (model::AutomationTarget::sendLevel, d->from, model::invalidId, {}, false, d->to);
        }

        /** A menu choice that runs only while the view exists and the song is the one the menu was made for. */
        [[nodiscard]] std::function<void()> safely (std::function<void()> f)
        {
            return [this, alive = juce::Component::SafePointer<juce::Component> (&view), token = now(), f = std::move (f)]
            {
                if (alive != nullptr && current (token)) f();
            };
        }

        void askName (int channel)
        {
            auto* w = new juce::AlertWindow ("Rename channel", {}, juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", channelName (studio.project(), channel));
            w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create (
                [this, alive = juce::Component::SafePointer<juce::Component> (&view), token = now(), channel, w] (int result)
                {
                    if (result == 1 && alive != nullptr && current (token)) rename (channel, w->getTextEditorContents ("name"));
                }), true);
        }

        void pickEffect (int channel, juce::Rectangle<int> anchor)
        {
            const auto alive = juce::Component::SafePointer<juce::Component> (&view);
            const auto addPlugin = [this, alive, channel, token = now()] (const juce::String& path)
            {
                if (alive != nullptr && current (token)) studio.setMessage (studio.addPluginEffect (channel, path).message);
            };
            EffectPicker::open (view, anchor, [this, alive, channel, addPlugin, token = now()] (EffectPicker::Choice c)
            {
                if (alive == nullptr) return;
                if (c.builtIn) { if (current (token)) addEffect (channel, *c.builtIn); }
                else if (c.pluginPath.isNotEmpty()) addPlugin (c.pluginPath);
                else
                {
                    auto chooser = std::make_shared<juce::FileChooser> ("Choose an effect plugin", juce::File(), "*.vst3;*.clap;*.component;*.lv2");
                    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectDirectories,
                                          [chooser, addPlugin] (const juce::FileChooser& fc) { if (fc.getResult() != juce::File()) addPlugin (fc.getResult().getFullPathName()); });
                }
            }, &studio.pluginCatalog(), &studio.pluginPolicy());
        }

        Studio& studio;
        juce::Component& view;
        Hooks hooks;
        int revision = 0;
        std::optional<Drag> drag;
        juce::uint32 wheelTime = 0;
        int wheelFrom = noChannel, wheelTo = noChannel;
        Token wheelToken;
    };
}
