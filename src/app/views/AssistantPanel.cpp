#include "AssistantPanel.h"

#include "../AnalysisTools.h"

#include <algorithm>

namespace ms::app
{
    using namespace ui;
    namespace as = ms::assistant;

    // ------------------------------------------------------------------------- log
    namespace
    {
        enum EntryKind { user = 0, reply = 1, change = 2, problem = 3, failure = 4, note = 5, call = 6 };
        constexpr int lastKind = call;

        /** Tool calls and retries are details: shown only when the user asks for them. */
        bool isDetail (EntryKind k) { return k == call || k == problem; }

        // Chat history limits, so a song file never balloons.
        constexpr int maxChats = 30;
        constexpr int maxEntriesPerChat = 600;
        constexpr int maxEntryChars = 20000;

        struct Entry
        {
            EntryKind kind = reply;
            juce::String text;
        };

        constexpr int logPad = space::md;
    }

    class AssistantPanel::Log final : public juce::Component
    {
    public:
        std::vector<Entry> entries;
        bool working = false;
        bool showDetails = false;
        int phase = 0;

        size_t add (EntryKind k, const juce::String& t)
        {
            entries.push_back ({ k, t });
            relayout();
            return entries.size() - 1;
        }

        void setText (size_t i, const juce::String& t)
        {
            if (i < entries.size()) { entries[i].text = t; relayout(); }
        }

        void appendText (size_t i, const juce::String& t)
        {
            if (i < entries.size()) { entries[i].text << t; relayout(); }
        }

        void remove (size_t i)
        {
            if (i < entries.size()) { entries.erase (entries.begin() + static_cast<std::ptrdiff_t> (i)); relayout(); }
        }

        [[nodiscard]] bool shown (size_t i) const { return showDetails || ! isDetail (entries[i].kind); }
        [[nodiscard]] bool hasVisible() const
        {
            for (size_t i = 0; i < entries.size(); ++i)
                if (shown (i)) return true;
            return false;
        }

        void clear()
        {
            entries.clear();
            relayout();
        }

        void relayout()
        {
            const auto w = juce::jmax (120, getWidth());
            int y = logPad;
            for (size_t i = 0; i < entries.size(); ++i)
                if (shown (i))
                    y += heightOf (entries[i], w) + gapAfter (i);
            if (working) y += 28;
            setSize (w, y + logPad);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto w = getWidth();
            int y = logPad;
            for (size_t i = 0; i < entries.size(); ++i)
            {
                if (! shown (i))
                    continue;
                const auto& e = entries[i];
                const auto h = heightOf (e, w);
                paintEntry (g, e, { 0, y, w, h });
                y += h + gapAfter (i);
            }

            if (working)
            {
                auto r = juce::Rectangle<int> (logPad, y + 6, w - logPad * 2, 16);
                for (int d = 0; d < 3; ++d)
                {
                    const auto lit = (phase / 3) % 3 == d;
                    g.setColour (lit ? colour::accent : colour::textFaint);
                    g.fillEllipse (static_cast<float> (r.getX() + d * 10), static_cast<float> (r.getCentreY() - 3), 6.0f, 6.0f);
                }
                g.setColour (colour::textDim);
                g.setFont (font (type::label));
                g.drawText ("Working on your song", r.withTrimmedLeft (36), juce::Justification::centredLeft);
            }
        }

    private:
        static juce::AttributedString styled (const Entry& e)
        {
            juce::AttributedString s;
            s.setWordWrap (juce::AttributedString::byWord);
            switch (e.kind)
            {
                case user:    s.append (e.text, font (type::body), colour::text); break;
                case reply:   s.append (e.text, font (type::body), colour::text); break;
                case change:  s.append (e.text, font (type::label), colour::textDim); break;
                case problem: s.append (e.text, font (type::caption), colour::textFaint); break;
                case failure: s.append (e.text, font (type::label), colour::danger.brighter (0.3f)); break;
                case note:    s.append (e.text, font (type::label), colour::textFaint); break;
                case call:    s.append (e.text, monoFont (type::caption), colour::textFaint); break;
            }
            return s;
        }

        static int textWidth (const Entry& e, int w)
        {
            switch (e.kind)
            {
                case user:    return w - logPad * 2 - 40 - space::md * 2;
                case change:
                case problem:
                case call:    return w - logPad * 2 - 20;
                case failure: return w - logPad * 2 - space::md * 2;
                default:      return w - logPad * 2;
            }
        }

        static int textHeight (const Entry& e, int w)
        {
            juce::TextLayout layout;
            layout.createLayout (styled (e), static_cast<float> (juce::jmax (40, textWidth (e, w))));
            return static_cast<int> (std::ceil (layout.getHeight()));
        }

        static int heightOf (const Entry& e, int w)
        {
            const auto t = textHeight (e, w);
            return (e.kind == user || e.kind == failure) ? t + space::sm * 2 : t;
        }

        int gapAfter (size_t i) const
        {
            size_t next = i + 1;
            while (next < entries.size() && ! shown (next))
                ++next;
            if (next >= entries.size()) return 0;
            const auto line = [] (EntryKind k) { return k == change || k == problem || k == call; };
            return line (entries[i].kind) && line (entries[next].kind) ? space::xs : space::md;
        }

        static void paintEntry (juce::Graphics& g, const Entry& e, juce::Rectangle<int> r)
        {
            juce::TextLayout layout;
            const auto tw = static_cast<float> (juce::jmax (40, textWidth (e, r.getWidth())));
            layout.createLayout (styled (e), tw);
            const auto th = layout.getHeight();

            switch (e.kind)
            {
                case user:
                {
                    const auto bubbleW = juce::jmin (static_cast<float> (r.getWidth() - logPad * 2 - 40), layout.getWidth() + space::md * 2);
                    auto bubble = juce::Rectangle<float> (static_cast<float> (r.getRight() - logPad) - bubbleW, static_cast<float> (r.getY()),
                                                          bubbleW, th + space::sm * 2);
                    g.setColour (colour::accentSoft);
                    g.fillRoundedRectangle (bubble, size::radius + 2.0f);
                    layout.draw (g, bubble.reduced (space::md, space::sm));
                    break;
                }
                case change:
                case problem:
                case call:
                {
                    auto iconArea = juce::Rectangle<float> (static_cast<float> (logPad), static_cast<float> (r.getY()) + 1.0f, 12.0f, 12.0f);
                    if (e.kind == change)
                    {
                        juce::Path tick;
                        tick.startNewSubPath (iconArea.getX() + 1.5f, iconArea.getCentreY());
                        tick.lineTo (iconArea.getX() + 4.5f, iconArea.getBottom() - 2.0f);
                        tick.lineTo (iconArea.getRight() - 1.0f, iconArea.getY() + 2.0f);
                        g.setColour (colour::success);
                        g.strokePath (tick, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    }
                    else if (e.kind == call)
                    {
                        g.setColour (colour::textFaint);
                        const auto glyph = icons::details();
                        g.fillPath (glyph, glyph.getTransformToScaleToFit (iconArea.reduced (1.0f), true));
                    }
                    else
                    {
                        g.setColour (colour::textFaint);
                        g.fillEllipse (iconArea.reduced (4.0f));
                    }
                    layout.draw (g, { static_cast<float> (logPad + 20), static_cast<float> (r.getY()), tw, th });
                    break;
                }
                case failure:
                {
                    auto box = r.reduced (logPad, 0).toFloat();
                    g.setColour (colour::danger.withAlpha (0.12f));
                    g.fillRoundedRectangle (box, size::radius);
                    g.setColour (colour::danger.withAlpha (0.4f));
                    g.drawRoundedRectangle (box.reduced (0.5f), size::radius, 1.0f);
                    layout.draw (g, box.reduced (space::md, space::sm));
                    break;
                }
                default:
                    layout.draw (g, { static_cast<float> (logPad), static_cast<float> (r.getY()), tw, th });
                    break;
            }
        }
    };

    // ------------------------------------------------------------------------- composer
    class AssistantPanel::Composer final : public juce::Component
    {
    public:
        std::function<void (const juce::String&)> onSend;
        std::function<void()> onStop;

        Composer()
        {
            editor.setMultiLine (true, true);
            editor.setReturnKeyStartsNewLine (false);
            editor.setTextToShowWhenEmpty ("Ask your co-producer...  (Enter to send, Shift+Enter for a new line)", colour::textFaint);
            editor.setFont (font (type::body));
            editor.setIndents (space::sm, space::sm);
            lookAndFeelChanged();
            editor.onReturnKey = [this] { submit(); };
            editor.onTextChange = [this] { button.setEnabled (busy || editor.getText().trim().isNotEmpty()); };
            addAndMakeVisible (editor);

            button.onClick = [this] { if (busy) { if (onStop) onStop(); } else submit(); };
            button.setEnabled (false);
            addAndMakeVisible (button);
        }

        void lookAndFeelChanged() override
        {
            editor.setColour (juce::TextEditor::backgroundColourId, colour::control);
            editor.setColour (juce::TextEditor::outlineColourId, colour::line);
            editor.setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            editor.setColour (juce::TextEditor::textColourId, colour::text);
            editor.applyColourToAllText (colour::text);
            editor.setTextToShowWhenEmpty ("Ask your co-producer...  (Enter to send, Shift+Enter for a new line)", colour::textFaint);
        }

        void setBusy (bool b)
        {
            busy = b;
            button.setIcon (b ? icons::stop() : icons::send());
            button.setTooltip (b ? "Stop" : "Send (Enter)");
            button.setEnabled (b || editor.getText().trim().isNotEmpty());
            editor.setReadOnly (b);
        }

        void setAvailable (bool a)
        {
            editor.setEnabled (a);
            setAlpha (a ? 1.0f : 0.5f);
        }

        void focus() { editor.grabKeyboardFocus(); }

        void resized() override
        {
            auto r = getLocalBounds();
            button.setBounds (r.removeFromRight (size::controlHeight + space::xs).removeFromBottom (size::controlHeight + space::xs));
            r.removeFromRight (space::sm);
            editor.setBounds (r);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k.getKeyCode() == juce::KeyPress::returnKey && k.getModifiers().isShiftDown())
            {
                editor.insertTextAtCaret ("\n");
                return true;
            }
            return false;
        }

    private:
        void submit()
        {
            const auto t = editor.getText().trim();
            if (t.isEmpty() || busy || onSend == nullptr)
                return;
            editor.clear();
            onSend (t);
        }

        juce::TextEditor editor;
        IconButton button { "Send", icons::send() };
        bool busy = false;
    };

    // ------------------------------------------------------------------------- host
    /** The co-producer's view of the running app (ADR-0047). Runs on the message thread. */
    class AssistantPanel::Host final : public as::StudioHost
    {
    public:
        explicit Host (AssistantPanel& p) : panel (p) {}

        juce::var transportState() override
        {
            auto& studio = panel.studio;
            const auto& song = studio.project();
            const auto beat = studio.playhead();
            const auto perBar = song.beatsPerBar();
            auto* o = new juce::DynamicObject();
            o->setProperty ("playing", studio.isPlaying());
            o->setProperty ("recording", studio.isRecording());
            o->setProperty ("bar", static_cast<int> (std::floor (beat / perBar)) + 1);
            o->setProperty ("beat_in_bar", std::round ((std::fmod (beat, perBar) + 1.0) * 100.0) / 100.0);
            o->setProperty ("seconds", std::round (song.secondsAt (beat) * 1000.0) / 1000.0);
            o->setProperty ("bpm", song.bpm);
            o->setProperty ("time_signature", juce::String (song.timeSigNumerator) + "/" + juce::String (song.timeSigDenominator));
            o->setProperty ("loop", song.loopEnabled);
            return juce::var (o);
        }

        juce::String play() override
        {
            if (! panel.studio.isPlaying())
                panel.studio.togglePlay();
            return panel.studio.isPlaying() ? juce::String() : "playback did not start: " + panel.studio.lastMessage();
        }

        juce::String stop() override
        {
            if (panel.studio.isRecording())
                panel.studio.toggleRecord();
            if (panel.studio.isPlaying())
                panel.studio.stop();
            return {};
        }

        juce::String record() override
        {
            auto& studio = panel.studio;
            const auto wasRecording = studio.isRecording();
            studio.toggleRecord();
            if (! wasRecording && ! studio.isRecording())
                return "recording did not start: " + studio.lastMessage();
            return {};
        }

        juce::String goToBeat (double beat) override
        {
            panel.studio.setPlayhead (beat);
            return {};
        }

        juce::String save() override
        {
            auto& studio = panel.studio;
            if (studio.file() == juce::File())
                return "this song has never been saved; ask the user to save it once with File > Save As";
            const auto r = studio.saveTo (studio.file());
            return r.ok() ? juce::String() : juce::String::fromUTF8 (r.message().c_str());
        }

        juce::String undo() override
        {
            if (! panel.studio.undo())
                return "there is nothing to undo";
            panel.checkpointTaken = false;   // the next edit starts a new undo step
            return {};
        }

        juce::String redo() override
        {
            if (! panel.studio.redo())
                return "there is nothing to redo";
            panel.checkpointTaken = false;
            return {};
        }

        std::vector<std::string> inputs() override { return panel.studio.inputNames(); }

        std::vector<as::MixStage>& mixStages() override { return panel.mixStages; }

        std::vector<as::PluginChoice> plugins() override
        {
            std::vector<as::PluginChoice> out;
            for (const auto& e : panel.studio.pluginCatalog().entries())
                if (panel.studio.isPluginVisibleInPickers (e))
                    out.push_back ({ e.name, e.vendor, e.format, e.path, e.isInstrument });
            return out;
        }

        juce::var liveLevels() override
        {
            const auto r = panel.studio.player().loudnessReading();
            auto* o = new juce::DynamicObject();
            const auto round1 = [] (float v) { return std::round (v * 10.0f) / 10.0f; };
            o->setProperty ("playing", panel.studio.isPlaying());
            o->setProperty ("momentary_lufs", round1 (r.momentary));
            o->setProperty ("short_term_lufs", round1 (r.shortTerm));
            o->setProperty ("integrated_lufs", round1 (r.integrated));
            o->setProperty ("true_peak_dbtp", round1 (r.truePeakDb));
            o->setProperty ("loudness_range_lu", round1 (r.range));
            if (! panel.studio.isPlaying())
                o->setProperty ("note", "playback is stopped: momentary and short-term values fall to silence; integrated holds since the meter was reset");
            return juce::var (o);
        }

        as::ToolResult analyse (const juce::String& tool, const juce::var& input) override
        {
            // Normally the worker runs these off the message thread; this is the fallback.
            const std::atomic<bool> never { false };
            return runAnalysisTool (panel.studio.project(), tool, input, never);
        }

    private:
        AssistantPanel& panel;
    };

    // ------------------------------------------------------------------------- worker
    class AssistantPanel::Worker final : public juce::Thread
    {
    public:
        Worker (AssistantPanel& p, std::unique_ptr<as::ModelClient> frozenClient, juce::String request)
            : juce::Thread ("Co-producer"), panel (&p), client (std::move (frozenClient)), text (std::move (request)) {}

        std::atomic<bool> cancel { false };

        void run() override
        {
            const auto executor = [this] (const juce::String& name, const juce::var& input) { return runOnMessageThread (name, input); };
            const auto reporter = [this] (const as::Activity& a)
            {
                juce::MessageManager::callAsync ([safe = panel, a, gen = generation]
                {
                    if (auto* p = safe.getComponent(); p != nullptr && p->loadedGeneration == gen)
                        p->report (a);
                });
            };

            const auto edits = conversation->send (*client, text, executor, reporter, cancel);
            juce::MessageManager::callAsync ([safe = panel, edits] { if (auto* p = safe.getComponent()) p->finished (edits); });
        }

        as::Conversation* conversation = nullptr;
        int generation = -1;   // the song this request belongs to

    private:
        as::ToolResult runOnMessageThread (const juce::String& name, const juce::var& input)
        {
            // Analysis renders audio: take a copy of the song on the message thread, then
            // measure it here, so the app stays responsive (ADR-0048).
            if (const auto* spec = as::SongTools::find (name); spec != nullptr && spec->heavy)
            {
                auto copy = std::make_shared<std::optional<model::Project>>();
                auto copied = std::make_shared<juce::WaitableEvent>();
                juce::MessageManager::callAsync ([safe = panel, copy, copied, gen = generation]
                {
                    if (auto* p = safe.getComponent(); p != nullptr && p->studio.songGeneration() == gen)
                    {
                        auto song = p->studio.project();
                        song.clearListeners();
                        *copy = std::move (song);
                    }
                    copied->signal();
                });
                while (! copied->wait (100))
                    if (cancel.load() || threadShouldExit())
                        return as::ToolResult::failure ("cancelled by the user");
                if (! copy->has_value())
                    return as::ToolResult::failure ("the song was closed");
                return runAnalysisTool (**copy, name, input, cancel);
            }

            auto result = std::make_shared<as::ToolResult> (as::ToolResult::failure ("the window closed"));
            auto done = std::make_shared<juce::WaitableEvent>();
            auto abandoned = std::make_shared<std::atomic<bool>> (false);   // the request stopped while asking
            juce::MessageManager::callAsync ([safe = panel, result, done, abandoned, name, input, gen = generation]
            {
                auto* p = safe.getComponent();
                if (p == nullptr || p->studio.songGeneration() != gen)
                {
                    *result = as::ToolResult::failure ("the song was closed, so nothing was changed");
                    done->signal();
                    return;
                }

                const auto action = as::SongTools::destructiveAction (name, input);
                if (action.isEmpty() || ! p->store.option ("confirmRemovals", true))
                {
                    *result = runTool (*p, name, input);
                    done->signal();
                    return;
                }

                // Deleting something: ask first (the user can turn this off in the settings).
                auto options = juce::MessageBoxOptions::makeOptionsOkCancel (
                    juce::MessageBoxIconType::NoIcon, "Allow this removal?",
                    "The co-producer wants to " + action + ".\n\nUndo takes it back with the rest of this request. "
                    "You can turn this question off in the co-producer settings.",
                    "Allow", "Don't allow", p->getTopLevelComponent());
                juce::AlertWindow::showAsync (options, [safe, result, done, abandoned, name, input, gen] (int choice)
                {
                    auto* panelNow = safe.getComponent();
                    if (abandoned->load())
                        *result = as::ToolResult::failure ("cancelled by the user");
                    else if (panelNow == nullptr || panelNow->studio.songGeneration() != gen)
                        *result = as::ToolResult::failure ("the song was closed, so nothing was changed");
                    else if (choice == 1)
                        *result = runTool (*panelNow, name, input);
                    else
                        *result = as::ToolResult::failure ("the user declined this removal. Do not try it again; "
                                                           "say what you would have removed and ask how to continue");
                    done->signal();
                });
            });

            while (! done->wait (100))
                if (cancel.load() || threadShouldExit())
                {
                    abandoned->store (true);
                    return as::ToolResult::failure ("cancelled by the user");
                }
            return *result;
        }

        /** Runs one tool on the message thread. The first successful edit snapshots the song
            first, so the whole request undoes in one step. */
        static as::ToolResult runTool (AssistantPanel& p, const juce::String& name, const juce::var& input)
        {
            auto& studio = p.studio;
            const auto* spec = as::SongTools::find (name);
            if (spec == nullptr || ! spec->editsSong)
                return as::SongTools::run (studio.project(), name, input, p.host.get());

            auto before = studio.project();
            auto result = as::SongTools::run (studio.project(), name, input, p.host.get());
            if (result.ok && ! p.checkpointTaken)
            {
                studio.checkpointFrom (std::move (before));
                p.checkpointTaken = true;
            }
            return result;
        }

        juce::Component::SafePointer<AssistantPanel> panel;
        std::unique_ptr<as::ModelClient> client;
        juce::String text;
    };

    // ------------------------------------------------------------------------- panel
    AssistantPanel::AssistantPanel (Studio& s) : studio (s)
    {
        log = std::make_unique<Log>();
        composer = std::make_unique<Composer>();
        host = std::make_unique<Host> (*this);
        conversation = std::make_unique<as::Conversation> (as::Conversation::defaultSystemPrompt());

        viewport.setViewedComponent (log.get(), false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);
        addAndMakeVisible (*composer);

        for (auto* b : { &historyButton, &detailsButton, &newChatButton, &settingsButton })
        {
            b->setFlat (true);
            addAndMakeVisible (*b);
        }
        newChatButton.onClick = [this] { newChat(); };
        historyButton.onClick = [this] { showHistory(); };
        detailsButton.setClickingTogglesState (true);
        detailsButton.setToggleState (store.option ("showToolDetails", false), juce::dontSendNotification);
        log->showDetails = detailsButton.getToggleState();
        detailsButton.onClick = [this] { setShowDetails (detailsButton.getToggleState()); };
        settingsButton.onClick = [this] { showSettings(); };

        profileSwitcherButton.setTooltip (juce::String::fromUTF8 ("Active AI connection profile and model \xe2\x80\x94 click to switch profiles or manage connections"));
        profileSwitcherButton.onClick = [this] { showProfileSwitcher(); };
        addAndMakeVisible (profileSwitcherButton);

        connectButton.onClick = [this] { showSettings(); };
        addChildComponent (connectButton);

        for (auto* text : { "Make a 4-bar lo-fi beat at 82 BPM with kick, snare and hats",
                            "Write a warm bass line in E minor and loop it for 8 bars",
                            "Balance the mix: drums at -6 dB, keys a little left" })
        {
            auto* b = suggestions.add (new juce::TextButton (text));
            b->setConnectedEdges (0);
            b->onClick = [this, t = juce::String (text)] { send (t); };
            addChildComponent (b);
        }

        lookAndFeelChanged();
        composer->onSend = [this] (const juce::String& t) { send (t); };
        composer->onStop = [this] { stop(); };

        studio.addListener (this);
        AssistantConnectionsStore::addGlobalListener (this);
        {
            const auto initialState = store.load();
            if (const auto* active = initialState.activeProfile())
                lastActiveProfileId = active->id;
        }
        loadSongChats();
    }

    AssistantPanel::~AssistantPanel()
    {
        AssistantConnectionsStore::removeGlobalListener (this);
        studio.removeListener (this);
        stop();
        if (worker != nullptr)
            worker->stopThread (5000);
    }

    void AssistantPanel::lookAndFeelChanged()
    {
        connectButton.setColour (juce::TextButton::buttonColourId, colour::accent);
        connectButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
        profileSwitcherButton.setColour (juce::TextButton::buttonColourId, colour::raised);
        profileSwitcherButton.setColour (juce::TextButton::textColourOffId, colour::text);
        for (auto* b : suggestions)
        {
            b->setColour (juce::TextButton::buttonColourId, colour::control);
            b->setColour (juce::TextButton::textColourOffId, colour::textDim);
        }
        log->repaint();
    }

    bool AssistantPanel::isBusy() const noexcept { return worker != nullptr && worker->isThreadRunning(); }

    bool AssistantPanel::ready() const
    {
        if (demoReady)
            return true;
        const auto state = store.load();
        const auto* active = state.activeProfile();
        if (active == nullptr)
            return false;
        const auto cred = store.resolveCredential (*active);
        return as::ConnectionService::validateDraft (*active, cred.secret).valid;
    }

    juce::String AssistantPanel::activeCaption() const
    {
        const auto state = store.load();
        const auto* active = state.activeProfile();
        if (active == nullptr)
            return "No active AI connection";
        const bool isRemote = as::ConnectionService::isRemoteDestination (*active);
        const juce::String privacy = isRemote ? "song structure only, no audio" : "stays on this computer";
        return active->name + " (" + active->modelId + ")" + juce::String::fromUTF8 ("  \xc2\xb7  ") + privacy;
    }

    void AssistantPanel::updateProfileSwitcherButton()
    {
        const auto state = store.load();
        const auto* active = state.activeProfile();
        if (active == nullptr)
        {
            profileSwitcherButton.setButtonText (juce::String::fromUTF8 ("No connection  \xc2\xb7  Not connected  \xe2\x96\xbe"));
            return;
        }
        const auto cred = store.resolveCredential (*active);
        const auto val = as::ConnectionService::validateDraft (*active, cred.secret);
        as::VerificationStatus st = val.valid ? as::VerificationStatus::configured : as::VerificationStatus::unconfigured;
        if (auto ver = store.verification (active->id))
            st = ver->status;
        else if (demoReady)
            st = as::VerificationStatus::toolsVerified;

        juce::String label = active->name;
        if (active->modelId.isNotEmpty())
            label << juce::String::fromUTF8 (" \xc2\xb7 ") << active->modelId;
        label << juce::String::fromUTF8 (" \xc2\xb7 ") << as::verificationStatusLabel (st) << juce::String::fromUTF8 ("  \xe2\x96\xbe");
        profileSwitcherButton.setButtonText (label);
    }

    void AssistantPanel::showProfileSwitcher()
    {
        const auto state = store.load();
        juce::PopupMenu menu;
        menu.addSectionHeader ("Connection profiles");
        for (size_t i = 0; i < state.profiles.size(); ++i)
        {
            const auto& p = state.profiles[i];
            const bool isCurrent = (p.id == state.activeProfileId);
            juce::String item = p.name + "  (" + (p.modelId.isNotEmpty() ? p.modelId : juce::String ("no model")) + ")";
            menu.addItem (static_cast<int> (i) + 1, item, true, isCurrent);
        }
        menu.addSeparator();
        menu.addItem (1000, "Manage AI connections...");

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&profileSwitcherButton),
                            [safe = juce::Component::SafePointer<AssistantPanel> (this), profiles = state.profiles] (int choice)
                            {
                                auto* p = safe.getComponent();
                                if (p == nullptr || choice <= 0)
                                    return;
                                if (choice == 1000)
                                {
                                    p->showSettings();
                                    return;
                                }
                                const auto idx = static_cast<size_t> (choice - 1);
                                if (idx < profiles.size())
                                {
                                    const auto res = p->store.setActiveProfile (profiles[idx].id);
                                    if (res.failed())
                                        p->studio.setMessage (res.getErrorMessage());
                                    else
                                        p->studio.setMessage ("Co-producer switched to " + profiles[idx].name + " (" + profiles[idx].modelId + ")");
                                }
                            });
    }

    void AssistantPanel::aiConnectionsChanged()
    {
        const auto state = store.load();
        const juce::String nowActive = state.activeProfileId;
        if (nowActive != lastActiveProfileId)
        {
            lastActiveProfileId = nowActive;
            // Never leak prior endpoint conversation / opaque tool state to a newly selected profile.
            if (! isBusy())
                conversation->clear();
        }
        clearModelFixes();
        refreshState();
    }

    void AssistantPanel::setDemoReady (bool d)
    {
        demoReady = d;
        refreshState();
    }

    void AssistantPanel::refreshState()
    {
        const auto hasKey = ready();
        const auto empty = log->entries.empty() && ! isBusy();
        updateProfileSwitcherButton();
        connectButton.setVisible (! hasKey);
        for (auto* b : suggestions)
            b->setVisible (hasKey && empty);
        composer->setAvailable (hasKey);
        newChatButton.setEnabled (! isBusy() && ! log->entries.empty());
        historyButton.setEnabled (! isBusy() && studio.assistantChats().size() > 0);
        repaint();
        resized();
    }

    void AssistantPanel::focusPrompt() { composer->focus(); }

    void AssistantPanel::send (const juce::String& text)
    {
        if (isBusy() || text.trim().isEmpty())
            return;

        const auto state = store.load();
        const auto* active = state.activeProfile();
        if (active == nullptr)
        {
            showSettings();
            return;
        }
        const auto cred = store.resolveCredential (*active);
        const auto val = as::ConnectionService::validateDraft (*active, cred.secret);
        if (! val.valid)
        {
            log->add (failure, val.error + (val.recoveryHint.isNotEmpty() ? " " + val.recoveryHint : juce::String()));
            scrollToEnd();
            showSettings();
            return;
        }

        // Freeze the active profile's client for this entire turn (mid-flight switches never mix endpoints).
        auto frozenClient = as::ConnectionService::createClient (*active, cred.secret);
        if (frozenClient == nullptr)
        {
            showSettings();
            return;
        }

        if (active->id != lastActiveProfileId)
        {
            lastActiveProfileId = active->id;
            conversation->clear();
        }

        if (worker != nullptr)
            worker->stopThread (1000);

        clearModelFixes();
        log->add (user, text);
        log->working = true;
        log->relayout();
        scrollToEnd();
        checkpointTaken = false;
        streaming.clear();
        requestGeneration = studio.songGeneration();

        worker = std::make_unique<Worker> (*this, std::move (frozenClient), text);
        worker->conversation = conversation.get();
        worker->generation = requestGeneration;
        composer->setBusy (true);
        refreshState();
        worker->startThread();
        startTimerHz (12);
    }

    void AssistantPanel::stop()
    {
        if (worker != nullptr)
            worker->cancel = true;
    }

    void AssistantPanel::finished (int edits)
    {
        if (worker != nullptr)
            worker->stopThread (2000);
        stopTimer();
        log->working = false;
        log->relayout();
        composer->setBusy (false);
        streaming.clear();
        if (requestGeneration != loadedGeneration)
        {
            refreshState();   // the song was replaced while the request ran: nothing to keep
            return;
        }
        if (edits > 0)
        {
            const auto undoKey = juce::String (juce::SystemStats::getOperatingSystemType() & juce::SystemStats::MacOSX ? "Cmd+Z" : "Ctrl+Z");
            log->add (note, juce::String (edits) + (edits == 1 ? " change" : " changes") + ". " + undoKey + " undoes this request in one step.");
            studio.setMessage ("Co-producer made " + juce::String (edits) + (edits == 1 ? " change" : " changes"));
        }
        storeChat();
        scrollToEnd();
        refreshState();
    }

    void AssistantPanel::clearModelFixes()
    {
        if (modelFixes.isEmpty())
            return;
        modelFixes.clear();
        resized();
    }

    void AssistantPanel::offerModelRecovery()
    {
        if (demoReady)
            return;
        const auto state = store.load();
        const auto* active = state.activeProfile();
        clearModelFixes();

        // Explicit, non-destructive recovery only: NEVER silently overwrite the chosen model
        // or automatically replay an edit.
        auto* openConn = modelFixes.add (new juce::TextButton ("Open AI Connections..."));
        openConn->setTooltip ("Inspect connection status, refresh models, or test another model without replaying edits");
        openConn->onClick = [safe = juce::Component::SafePointer<AssistantPanel> (this)]
        {
            if (auto* p = safe.getComponent())
                p->showSettings();
        };

        if (active != nullptr && active->provider == as::ProviderKind::ollama && active->modelId.trim().isNotEmpty())
        {
            const auto wanted = active->modelId.trim();
            auto* b = modelFixes.add (new juce::TextButton ("Copy: ollama pull " + wanted));
            b->setTooltip ("Copies the command that downloads " + wanted + " in Ollama");
            b->onClick = [safe = juce::Component::SafePointer<AssistantPanel> (this), wanted]
            {
                juce::SystemClipboard::copyTextToClipboard ("ollama pull " + wanted);
                if (auto* p = safe.getComponent())
                    p->studio.setMessage ("Copied: ollama pull " + wanted + ". Run it in a terminal, then try again.");
            };
        }

        for (auto* b : modelFixes)
        {
            b->setColour (juce::TextButton::buttonColourId, colour::control);
            b->setColour (juce::TextButton::textColourOffId, colour::text);
            addAndMakeVisible (b);
        }
        resized();
    }

    void AssistantPanel::scrollToEnd()
    {
        viewport.setViewPosition (0, juce::jmax (0, log->getHeight() - viewport.getHeight()));
    }

    void AssistantPanel::report (const as::Activity& a)
    {
        using K = as::Activity::Kind;

        // Streamed text for blocks the final reply did not keep (it can drop a block it
        // replaced) goes once the reply moves on.
        const auto dropLeftovers = [this]
        {
            std::vector<size_t> rows;
            for (const auto& [block, row] : streaming)
                rows.push_back (row);
            std::sort (rows.rbegin(), rows.rend());
            for (auto row : rows)
                log->remove (row);
            streaming.clear();
        };

        switch (a.kind)
        {
            case K::assistantTextDelta:
                if (auto it = streaming.find (a.block); it != streaming.end())
                    log->appendText (it->second, a.text);
                else if (a.text.isNotEmpty())
                    streaming[a.block] = log->add (reply, a.text);
                break;

            case K::assistantText:
                if (auto it = streaming.find (a.block); it != streaming.end())
                {
                    log->setText (it->second, a.text);
                    streaming.erase (it);
                }
                else
                {
                    log->add (reply, a.text);
                }
                break;

            case K::toolCall:   dropLeftovers(); log->add (call, a.text); break;
            case K::toolDone:   dropLeftovers(); log->add (change, a.text); break;
            case K::toolFailed: dropLeftovers(); log->add (problem, "Retrying: " + a.text); break;
            case K::error:      streaming.clear(); log->add (failure, a.text); offerModelRecovery(); break;   // keep what streamed before it
            case K::finished:   dropLeftovers(); break;
            case K::notice:     dropLeftovers(); log->add (note, a.text); break;
        }
        scrollToEnd();
    }

    // ------------------------------------------------------------------------- chat history
    namespace
    {
        juce::var entriesToVar (const std::vector<Entry>& entries)
        {
            juce::Array<juce::var> list;
            const auto first = entries.size() > static_cast<size_t> (maxEntriesPerChat) ? entries.size() - maxEntriesPerChat : 0;
            for (size_t i = first; i < entries.size(); ++i)
            {
                auto* o = new juce::DynamicObject();
                o->setProperty ("kind", static_cast<int> (entries[i].kind));
                o->setProperty ("text", entries[i].text.substring (0, maxEntryChars));
                list.add (juce::var (o));
            }
            return list;
        }

        /** Reads a stored chat; anything malformed is skipped (the song file is user data). */
        std::vector<Entry> entriesFromVar (const juce::var& chat)
        {
            std::vector<Entry> out;
            if (const auto* list = chat["entries"].getArray())
                for (const auto& v : *list)
                {
                    if (! v.isObject() || ! v["text"].isString())
                        continue;
                    const int kind = v["kind"];
                    if (kind < 0 || kind > lastKind)
                        continue;
                    out.push_back ({ static_cast<EntryKind> (kind), v["text"].toString().substring (0, maxEntryChars) });
                    if (out.size() >= static_cast<size_t> (maxEntriesPerChat))
                        break;
                }
            return out;
        }

        juce::String chatTitle (const juce::var& chat)
        {
            auto t = chat["title"].toString().replaceCharacters ("\r\n\t", "   ").trim();
            if (t.length() > 60)
                t = t.substring (0, 57).trimEnd() + "...";
            return t.isEmpty() ? juce::String ("Chat") : t;
        }
    }

    void AssistantPanel::storeChat()
    {
        if (log->entries.empty())
            return;

        juce::Array<juce::var> chats;
        if (const auto* existing = studio.assistantChats().getArray())
            chats = *existing;

        juce::String title;
        for (const auto& e : log->entries)
            if (e.kind == user) { title = e.text; break; }

        auto* o = new juce::DynamicObject();
        const auto now = juce::Time::currentTimeMillis();
        o->setProperty ("title", title.substring (0, 200));
        o->setProperty ("created", activeChat >= 0 && activeChat < chats.size() ? chats[activeChat].getProperty ("created", now) : juce::var (now));
        o->setProperty ("updated", now);
        o->setProperty ("entries", entriesToVar (log->entries));

        if (activeChat >= 0 && activeChat < chats.size())
            chats.set (activeChat, juce::var (o));
        else
        {
            chats.add (juce::var (o));
            activeChat = chats.size() - 1;
        }

        while (chats.size() > maxChats)   // drop the oldest chat that is not the open one
        {
            const int victim = activeChat == 0 ? 1 : 0;
            chats.remove (victim);
            if (victim < activeChat) --activeChat;
        }

        studio.setAssistantChats (chats);
    }

    void AssistantPanel::loadSongChats()
    {
        loadedGeneration = studio.songGeneration();
        if (isBusy())
            stop();   // its edits belong to the song that just closed; it refuses them
        conversation->clear();
        log->clear();
        streaming.clear();
        mixStages.clear();   // stages hold copies of the song that just closed
        activeChat = -1;
        const auto count = studio.assistantChats().size();
        if (count > 0)
            openChat (count - 1);   // the most recent chat
        else
            refreshState();
    }

    void AssistantPanel::projectChanged()
    {
        if (studio.songGeneration() != loadedGeneration)
            loadSongChats();
        else
            refreshState();
    }

    void AssistantPanel::newChat()
    {
        if (isBusy())
            return;
        conversation->clear();
        log->clear();
        activeChat = -1;
        refreshState();
        focusPrompt();
    }

    void AssistantPanel::openChat (int index)
    {
        const auto& chats = studio.assistantChats();
        if (isBusy() || index < 0 || index >= chats.size())
            return;

        log->clear();
        std::vector<std::pair<bool, juce::String>> turns;
        for (auto& e : entriesFromVar (chats[index]))
        {
            if (e.kind == user || e.kind == reply)
                turns.emplace_back (e.kind == user, e.text);
            log->entries.push_back (std::move (e));
        }
        log->relayout();
        conversation->restore (turns);
        activeChat = index;
        refreshState();
        scrollToEnd();
    }

    void AssistantPanel::showHistory()
    {
        const auto chats = studio.assistantChats();
        if (isBusy() || chats.size() == 0)
            return;

        juce::PopupMenu m;
        m.addSectionHeader ("Chats in this song");
        for (int i = chats.size(); --i >= 0;)
        {
            const auto when = juce::Time (static_cast<juce::int64> (chats[i].getProperty ("updated", chats[i]["created"])));
            m.addItem (1 + i, chatTitle (chats[i]) + "  ·  " + when.formatted ("%d %b, %H:%M"), true, i == activeChat);
        }
        m.addSeparator();
        m.addItem (1001, "Export this chat...", ! log->entries.empty());
        m.addItem (1000, "Delete this chat", activeChat >= 0);

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (historyButton),
                         [safe = juce::Component::SafePointer<AssistantPanel> (this)] (int id)
        {
            auto* p = safe.getComponent();
            if (p == nullptr || id == 0)
                return;
            if (id == 1001)
            {
                const auto start = p->studio.file() == juce::File()
                    ? juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Co-producer chat.md")
                    : p->studio.file().getSiblingFile (juce::File::createLegalFileName (p->studio.songTitle() + " - chat.md"));
                p->chooser = std::make_unique<juce::FileChooser> ("Export chat", start, "*.md");
                p->chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                             | juce::FileBrowserComponent::warnAboutOverwriting,
                                         [safe] (const juce::FileChooser& fc)
                {
                    auto* panel = safe.getComponent();
                    const auto target = fc.getResult();
                    if (panel == nullptr || target == juce::File())
                        return;
                    const auto file = target.withFileExtension (".md");
                    if (file.replaceWithText (panel->chatAsMarkdown(), false, false, "\n"))
                        panel->studio.setMessage ("Exported the chat to " + file.getFileName());
                    else
                        panel->studio.setMessage ("Could not write " + file.getFullPathName());
                });
                return;
            }
            if (id != 1000)
            {
                p->openChat (id - 1);
                return;
            }

            auto options = juce::MessageBoxOptions::makeOptionsOkCancel (
                juce::MessageBoxIconType::NoIcon, "Delete this chat?",
                "The chat is removed from this song's history. Changes it made to the song stay.", "Delete", "Cancel",
                p->getTopLevelComponent());
            juce::AlertWindow::showAsync (options, [safe] (int choice)
            {
                auto* panel = safe.getComponent();
                if (panel == nullptr || choice != 1 || panel->activeChat < 0 || panel->isBusy())
                    return;
                juce::Array<juce::var> chats;
                if (const auto* existing = panel->studio.assistantChats().getArray())
                    chats = *existing;
                if (panel->activeChat < chats.size())
                    chats.remove (panel->activeChat);
                panel->activeChat = -1;
                panel->studio.setAssistantChats (chats);
                panel->newChat();
            });
        });
    }

    juce::String AssistantPanel::chatAsMarkdown() const
    {
        juce::String md;
        md << "# Co-producer chat: " << studio.songTitle() << "\n\n";
        for (size_t i = 0; i < log->entries.size(); ++i)
        {
            if (! log->shown (i))
                continue;
            const auto& e = log->entries[i];
            switch (e.kind)
            {
                case user:    md << "**You:** " << e.text << "\n\n"; break;
                case reply:   md << "**Co-producer:** " << e.text << "\n\n"; break;
                case change:  md << "- " << e.text << "\n"; break;
                case call:    md << "- `" << e.text.replace ("`", "'") << "`\n"; break;
                case problem: md << "- " << e.text << "\n"; break;
                case failure: md << "> " << e.text << "\n\n"; break;
                case note:    md << "_" << e.text << "_\n\n"; break;
            }
            const auto next = i + 1 < log->entries.size() ? log->entries[i + 1].kind : note;
            const auto isLine = e.kind == change || e.kind == call || e.kind == problem;
            if (isLine && ! (next == change || next == call || next == problem))
                md << "\n";
        }
        return md.trimEnd() + "\n";
    }

    void AssistantPanel::setShowDetails (bool show)
    {
        detailsButton.setToggleState (show, juce::dontSendNotification);
        if (const auto res = store.setOption ("showToolDetails", show); res.failed())
            studio.setMessage (res.getErrorMessage());
        log->showDetails = show;
        log->relayout();
        refreshState();
    }

    void AssistantPanel::timerCallback()
    {
        log->phase = ++spinnerPhase;
        log->repaint();
    }

    void AssistantPanel::addDemoEntry (int kind, const juce::String& text)
    {
        log->add (static_cast<EntryKind> (juce::jlimit (0, static_cast<int> (lastKind), kind)), text);
        refreshState();
    }

    void AssistantPanel::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        auto r = getLocalBounds();
        drawPanelHeader (g, r.removeFromTop (size::panelHeaderHeight), "Co-producer");

        g.setColour (colour::hairline);
        g.fillRect (0, 0, 1, getHeight());

        r.removeFromTop (30); // active profile/model switcher bar
        if (! ready())
        {
            auto body = r.reduced (space::lg).withTrimmedTop (space::lg);
            auto iconArea = body.removeFromTop (40);
            drawIcon (g, icons::sparkle(), iconArea.withSizeKeepingCentre (36, 36).toFloat(), colour::accent, true);
            body.removeFromTop (space::md);

            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Edit your song by describing it", body.removeFromTop (22), juce::Justification::centred);
            body.removeFromTop (space::sm);

            juce::AttributedString s;
            s.setJustification (juce::Justification::centred);
            s.append ("Ask for a beat, a bass line, chords or a mix change, and the co-producer makes the edits for you. "
                      "One request is one undo step.\n\n"
                      "Connect Anthropic Claude, Google Gemini, Ollama, LM Studio, llama.cpp or another OpenAI-compatible server. "
                      "Choose a discovered model or enter any exact model ID manually. Nothing is sent until you set up a profile "
                      "and send a request. Cloud providers receive only the song's structure; audio never leaves your computer.",
                      font (type::label), colour::textDim);
            juce::TextLayout layout;
            layout.createLayout (s, static_cast<float> (body.getWidth()));
            layout.draw (g, body.removeFromTop (static_cast<int> (layout.getHeight()) + 1).toFloat());
            return;
        }

        if (log->entries.empty() && ! isBusy())
        {
            auto body = r.reduced (space::lg).withTrimmedTop (space::md);
            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            g.drawFittedText ("Describe what you want. Try one of these:", body.removeFromTop (20), juce::Justification::centredLeft, 1);
        }

        // Footer caption under the composer.
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        g.drawText (activeCaption(),
                    getLocalBounds().removeFromBottom (space::lg + space::xs).reduced (space::md, 0), juce::Justification::centredLeft);
    }

    void AssistantPanel::resized()
    {
        auto r = getLocalBounds();
        auto header = r.removeFromTop (size::panelHeaderHeight).reduced (space::xs, space::xs);
        settingsButton.setBounds (header.removeFromRight (header.getHeight()));
        header.removeFromRight (space::xxs);
        newChatButton.setBounds (header.removeFromRight (header.getHeight()));
        header.removeFromRight (space::xxs);
        historyButton.setBounds (header.removeFromRight (header.getHeight()));
        header.removeFromRight (space::xxs);
        detailsButton.setBounds (header.removeFromRight (header.getHeight()));

        auto switcherBar = r.removeFromTop (30).reduced (space::sm, space::xs);
        profileSwitcherButton.setBounds (switcherBar);

        const auto hasKey = connectButton.isVisible() == false;
        if (! hasKey)
        {
            viewport.setVisible (false);
            composer->setVisible (false);
            connectButton.setBounds (r.withSizeKeepingCentre (juce::jmin (220, r.getWidth() - space::xl * 2), 36)
                                         .withY (juce::jmin (r.getBottom() - 60, r.getY() + 310)));
            return;
        }

        viewport.setVisible (true);
        composer->setVisible (true);
        r.removeFromBottom (space::lg + space::xs);  // caption
        composer->setBounds (r.removeFromBottom (76).reduced (space::md, 0));
        r.removeFromBottom (space::sm);

        if (! modelFixes.isEmpty())
        {
            // One button per row, newest choice nearest the prompt box.
            for (int i = modelFixes.size(); --i >= 0;)
            {
                modelFixes[i]->setBounds (r.removeFromBottom (28).reduced (space::md, 0));
                r.removeFromBottom (space::xs);
            }
            r.removeFromBottom (space::xs);
        }

        if (suggestions.getFirst() != nullptr && suggestions.getFirst()->isVisible())
        {
            auto area = r.reduced (space::lg).withTrimmedTop (space::md + 24);
            for (auto* b : suggestions)
            {
                b->setBounds (area.removeFromTop (44));
                area.removeFromTop (space::sm);
            }
        }

        viewport.setBounds (r);
        log->setSize (r.getWidth() - viewport.getScrollBarThickness(), log->getHeight());
        log->relayout();
    }

    // ------------------------------------------------------------------------- shared AI Connections dialog (ADR-0168)
    juce::Image AssistantPanel::settingsSnapshot (bool local)
    {
        AiConnectionsDialog dialog (store);
        dialog.previewForScreenshot (local);
        return dialog.createComponentSnapshot (dialog.getLocalBounds(), true, 1.0f);
    }

    void AssistantPanel::showSettings()
    {
        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Co-Producer AI Connections";
        AiConnectionsDialog::Callbacks cb;
        cb.onSaved = [safe = juce::Component::SafePointer<AssistantPanel> (this)]
        {
            if (auto* p = safe.getComponent())
            {
                p->clearModelFixes();
                p->refreshState();
                p->resized();
            }
        };
        auto* dialog = new AiConnectionsDialog (store, std::move (cb));
        o.content.setOwned (dialog);
        o.dialogBackgroundColour = colour::panel;
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        o.componentToCentreAround = appMainWindow() != nullptr ? appMainWindow() : getTopLevelComponent();
        launchDialogOnActiveMonitor (o, this);
    }
}
