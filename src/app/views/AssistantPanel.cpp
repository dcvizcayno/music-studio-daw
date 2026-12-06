#include "AssistantPanel.h"

#if JUCE_MAC || JUCE_LINUX || JUCE_BSD
 #include <sys/stat.h>
#endif

namespace ms::app
{
    using namespace ui;
    namespace as = ms::assistant;

    // ------------------------------------------------------------------------- settings store
    AssistantSettingsStore::AssistantSettingsStore()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "assistant";
        o.folderName = "Music Studio";
        o.filenameSuffix = ".settings";
        o.osxLibrarySubFolder = "Application Support";
        o.storageFormat = juce::PropertiesFile::storeAsXML;
        props = std::make_unique<juce::PropertiesFile> (o);
    }

    juce::File AssistantSettingsStore::file() const { return props->getFile(); }

    bool AssistantSettingsStore::keyFromEnvironment() const
    {
        return props->getValue ("apiKey").isEmpty()
            && juce::SystemStats::getEnvironmentVariable ("ANTHROPIC_API_KEY", {}).isNotEmpty();
    }

    as::AnthropicSettings AssistantSettingsStore::load() const
    {
        as::AnthropicSettings s;
        s.apiKey = props->getValue ("apiKey");
        if (s.apiKey.isEmpty())
            s.apiKey = juce::SystemStats::getEnvironmentVariable ("ANTHROPIC_API_KEY", {});
        const auto model = props->getValue ("model", s.model);
        if (as::AnthropicSettings::models().contains (model)) s.model = model;
        const auto effort = props->getValue ("effort", s.effort);
        if (as::AnthropicSettings::efforts().contains (effort)) s.effort = effort;
        return s;
    }

    void AssistantSettingsStore::save (const as::AnthropicSettings& s)
    {
        props->setValue ("apiKey", s.apiKey.trim());
        props->setValue ("model", s.model);
        props->setValue ("effort", s.effort);
        props->saveIfNeeded();
       #if JUCE_MAC || JUCE_LINUX || JUCE_BSD
        // The key is a credential: owner read/write only.
        ::chmod (props->getFile().getFullPathName().toRawUTF8(), 0600);
       #endif
    }

    // ------------------------------------------------------------------------- log
    namespace
    {
        enum EntryKind { user = 0, reply = 1, change = 2, problem = 3, failure = 4, note = 5 };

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
        int phase = 0;

        void add (EntryKind k, const juce::String& t)
        {
            entries.push_back ({ k, t });
            relayout();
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
            }
            return s;
        }

        static int textWidth (const Entry& e, int w)
        {
            switch (e.kind)
            {
                case user:    return w - logPad * 2 - 40 - space::md * 2;
                case change:
                case problem: return w - logPad * 2 - 20;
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
            if (i + 1 >= entries.size()) return 0;
            const auto a = entries[i].kind, b = entries[i + 1].kind;
            const auto small = (a == change || a == problem) && (b == change || b == problem);
            return small ? space::xs : space::md;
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

    // ------------------------------------------------------------------------- worker
    class AssistantPanel::Worker final : public juce::Thread
    {
    public:
        Worker (AssistantPanel& p, as::AnthropicSettings s, juce::String request)
            : juce::Thread ("Co-producer"), panel (&p), client (std::move (s)), text (std::move (request)) {}

        std::atomic<bool> cancel { false };

        void run() override
        {
            const auto executor = [this] (const juce::String& name, const juce::var& input) { return runOnMessageThread (name, input); };
            const auto reporter = [this] (const as::Activity& a)
            {
                juce::MessageManager::callAsync ([safe = panel, a]
                {
                    if (auto* p = safe.getComponent())
                    {
                        switch (a.kind)
                        {
                            case as::Activity::Kind::assistantText: p->log->add (reply, a.text); break;
                            case as::Activity::Kind::toolDone:      p->log->add (change, a.text); break;
                            case as::Activity::Kind::toolFailed:    p->log->add (problem, "Retrying: " + a.text); break;
                            case as::Activity::Kind::error:         p->log->add (failure, a.text); break;
                            case as::Activity::Kind::finished:      break;
                        }
                        p->viewport.setViewPosition (0, juce::jmax (0, p->log->getHeight() - p->viewport.getHeight()));
                    }
                });
            };

            const auto edits = conversation->send (client, text, executor, reporter, cancel);
            juce::MessageManager::callAsync ([safe = panel, edits] { if (auto* p = safe.getComponent()) p->finished (edits); });
        }

        as::Conversation* conversation = nullptr;

    private:
        as::ToolResult runOnMessageThread (const juce::String& name, const juce::var& input)
        {
            auto result = std::make_shared<as::ToolResult> (as::ToolResult::failure ("the window closed"));
            auto done = std::make_shared<juce::WaitableEvent>();
            juce::MessageManager::callAsync ([safe = panel, result, done, name, input]
            {
                if (auto* p = safe.getComponent())
                {
                    auto& studio = p->studio;
                    const auto* spec = as::SongTools::find (name);
                    if (spec != nullptr && spec->editsSong)
                    {
                        // Snapshot before the first successful edit so the whole request undoes in one step.
                        auto before = studio.project();
                        *result = as::SongTools::run (studio.project(), name, input);
                        if (result->ok && ! p->checkpointTaken)
                        {
                            studio.checkpointFrom (std::move (before));
                            p->checkpointTaken = true;
                        }
                    }
                    else
                    {
                        *result = as::SongTools::run (studio.project(), name, input);
                    }
                }
                done->signal();
            });

            while (! done->wait (100))
                if (cancel.load() || threadShouldExit())
                    return as::ToolResult::failure ("cancelled by the user");
            return *result;
        }

        juce::Component::SafePointer<AssistantPanel> panel;
        as::AnthropicClient client;
        juce::String text;
    };

    // ------------------------------------------------------------------------- panel
    AssistantPanel::AssistantPanel (Studio& s) : studio (s)
    {
        log = std::make_unique<Log>();
        composer = std::make_unique<Composer>();
        conversation = std::make_unique<as::Conversation> (as::Conversation::defaultSystemPrompt());

        viewport.setViewedComponent (log.get(), false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);
        addAndMakeVisible (*composer);

        for (auto* b : { &newChatButton, &settingsButton })
        {
            b->setFlat (true);
            addAndMakeVisible (*b);
        }
        newChatButton.onClick = [this]
        {
            if (isBusy()) return;
            conversation->clear();
            log->clear();
            refreshState();
        };
        settingsButton.onClick = [this] { showSettings(); };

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

        refreshState();
    }

    AssistantPanel::~AssistantPanel()
    {
        stop();
        if (worker != nullptr)
            worker->stopThread (5000);
    }

    void AssistantPanel::lookAndFeelChanged()
    {
        connectButton.setColour (juce::TextButton::buttonColourId, colour::accent);
        connectButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
        for (auto* b : suggestions)
        {
            b->setColour (juce::TextButton::buttonColourId, colour::control);
            b->setColour (juce::TextButton::textColourOffId, colour::textDim);
        }
        log->repaint();
    }

    bool AssistantPanel::isBusy() const noexcept { return worker != nullptr && worker->isThreadRunning(); }

    bool AssistantPanel::ready() const { return demoReady || store.load().apiKey.isNotEmpty(); }

    void AssistantPanel::setDemoReady (bool d)
    {
        demoReady = d;
        refreshState();
    }

    void AssistantPanel::refreshState()
    {
        const auto hasKey = ready();
        const auto empty = log->entries.empty() && ! isBusy();
        connectButton.setVisible (! hasKey);
        for (auto* b : suggestions)
            b->setVisible (hasKey && empty);
        composer->setAvailable (hasKey);
        newChatButton.setEnabled (! isBusy());
        repaint();
        resized();
    }

    void AssistantPanel::focusPrompt() { composer->focus(); }

    void AssistantPanel::send (const juce::String& text)
    {
        if (isBusy() || text.trim().isEmpty())
            return;

        const auto settings = store.load();
        if (settings.apiKey.isEmpty())
        {
            showSettings();
            return;
        }

        if (worker != nullptr)
            worker->stopThread (1000);

        log->add (user, text);
        log->working = true;
        log->relayout();
        checkpointTaken = false;

        worker = std::make_unique<Worker> (*this, settings, text);
        worker->conversation = conversation.get();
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
        if (edits > 0)
        {
            const auto undoKey = juce::String (juce::SystemStats::getOperatingSystemType() & juce::SystemStats::MacOSX ? "Cmd+Z" : "Ctrl+Z");
            log->add (note, juce::String (edits) + (edits == 1 ? " change" : " changes") + ". " + undoKey + " undoes this request in one step.");
            studio.setMessage ("Co-producer made " + juce::String (edits) + (edits == 1 ? " change" : " changes"));
        }
        viewport.setViewPosition (0, juce::jmax (0, log->getHeight() - viewport.getHeight()));
        refreshState();
    }

    void AssistantPanel::timerCallback()
    {
        log->phase = ++spinnerPhase;
        log->repaint();
    }

    void AssistantPanel::addDemoEntry (int kind, const juce::String& text)
    {
        log->add (static_cast<EntryKind> (juce::jlimit (0, 5, kind)), text);
        refreshState();
    }

    void AssistantPanel::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        auto r = getLocalBounds();
        drawPanelHeader (g, r.removeFromTop (size::panelHeaderHeight), "Co-producer");

        g.setColour (colour::hairline);
        g.fillRect (0, 0, 1, getHeight());

        const auto settings = store.load();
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
                      "It runs on Claude with your own Anthropic API key. Nothing is sent until you add a key and send a request. "
                      "Then the song's structure (names, notes, steps, mixer settings) goes to Anthropic; audio never does.",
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
        g.drawText (as::AnthropicClient (settings).displayName() + "  ·  song structure only, no audio",
                    getLocalBounds().removeFromBottom (space::lg + space::xs).reduced (space::md, 0), juce::Justification::centredLeft);
    }

    void AssistantPanel::resized()
    {
        auto r = getLocalBounds();
        auto header = r.removeFromTop (size::panelHeaderHeight).reduced (space::xs, space::xs);
        settingsButton.setBounds (header.removeFromRight (header.getHeight()));
        header.removeFromRight (space::xxs);
        newChatButton.setBounds (header.removeFromRight (header.getHeight()));

        const auto hasKey = connectButton.isVisible() == false;
        if (! hasKey)
        {
            viewport.setVisible (false);
            composer->setVisible (false);
            connectButton.setBounds (r.withSizeKeepingCentre (juce::jmin (220, r.getWidth() - space::xl * 2), 36)
                                         .withY (juce::jmin (r.getBottom() - 60, r.getY() + 330)));
            return;
        }

        viewport.setVisible (true);
        composer->setVisible (true);
        r.removeFromBottom (space::lg + space::xs);  // caption
        composer->setBounds (r.removeFromBottom (76).reduced (space::md, 0));
        r.removeFromBottom (space::sm);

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

    // ------------------------------------------------------------------------- settings dialog
    namespace
    {
        class SettingsDialog final : public juce::Component
        {
        public:
            SettingsDialog (AssistantSettingsStore& st, std::function<void()> changed) : store (st), onChanged (std::move (changed))
            {
                const auto s = store.load();
                const auto fromEnv = store.keyFromEnvironment();

                key.setPasswordCharacter (static_cast<juce::juce_wchar> (0x2022));
                key.setText (fromEnv ? juce::String() : s.apiKey, false);
                key.setTextToShowWhenEmpty (fromEnv ? "Using ANTHROPIC_API_KEY from the environment" : "sk-ant-...", colour::textFaint);
                key.setFont (monoFont (type::label));
                key.setIndents (space::sm, space::sm);

                const juce::StringArray modelNames { "Claude Opus 5.5 (best results)", "Claude Sonnet 5.5 (faster, cheaper)", "Claude Haiku 5.5 (fastest, cheapest)" };
                model.addItemList (modelNames, 1);
                model.setSelectedItemIndex (juce::jmax (0, as::AnthropicSettings::models().indexOf (s.model)), juce::dontSendNotification);

                effort.addItemList ({ "Quick", "Balanced", "Thorough" }, 1);
                effort.setSelectedItemIndex (juce::jmax (0, as::AnthropicSettings::efforts().indexOf (s.effort)), juce::dontSendNotification);

                getKey.setURL (juce::URL ("https://console.anthropic.com/settings/keys"));
                getKey.setFont (font (type::label), false, juce::Justification::centredLeft);

                save.onClick = [this] { apply (false); };
                removeKey.onClick = [this] { apply (true); };
                cancel.onClick = [this] { close(); };
                removeKey.setEnabled (! fromEnv && s.apiKey.isNotEmpty());

                for (juce::Component* c : std::initializer_list<juce::Component*> { &key, &model, &effort, &getKey, &save, &removeKey, &cancel })
                    addAndMakeVisible (c);
                setSize (460, 360);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                g.setColour (colour::textDim);
                g.setFont (font (type::label, Weight::medium));
                g.drawText ("Anthropic API key", 24, 20, 300, 16, juce::Justification::centredLeft);
                g.drawText ("Model", 24, 132, 200, 16, juce::Justification::centredLeft);
                g.drawText ("Depth", 248, 132, 180, 16, juce::Justification::centredLeft);

                juce::AttributedString s;
                s.append ("The key is stored only on this computer, in " + store.file().getFileName()
                          + ", and is sent only to api.anthropic.com. Usage is billed to your Anthropic account. "
                            "Requests send the song's structure, never audio.", font (type::caption), colour::textFaint);
                juce::TextLayout layout;
                layout.createLayout (s, 412.0f);
                layout.draw (g, { 24.0f, 212.0f, 412.0f, 60.0f });
            }

            void resized() override
            {
                key.setBounds (24, 40, 412, 32);
                getKey.setBounds (20, 78, 300, 22);
                model.setBounds (24, 152, 212, 30);
                effort.setBounds (248, 152, 188, 30);
                removeKey.setBounds (24, 300, 110, 32);
                cancel.setBounds (232, 300, 96, 32);
                save.setBounds (340, 300, 96, 32);
            }

        private:
            void apply (bool forget)
            {
                auto s = store.load();
                s.apiKey = forget ? juce::String() : key.getText().trim();
                if (! forget && s.apiKey.isEmpty() && store.keyFromEnvironment())
                    s.apiKey = {};   // keep using the environment variable
                s.model = as::AnthropicSettings::models()[juce::jmax (0, model.getSelectedItemIndex())];
                s.effort = as::AnthropicSettings::efforts()[juce::jmax (0, effort.getSelectedItemIndex())];
                store.save (s);
                if (onChanged) onChanged();
                close();
            }

            void close()
            {
                if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                    w->exitModalState (0);
            }

            AssistantSettingsStore& store;
            std::function<void()> onChanged;
            juce::TextEditor key;
            juce::ComboBox model, effort;
            juce::HyperlinkButton getKey { "Get a key in the Anthropic Console", {} };
            juce::TextButton save { "Save" }, removeKey { "Remove key" }, cancel { "Cancel" };
        };
    }

    void AssistantPanel::showSettings()
    {
        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Co-producer settings";
        o.content.setOwned (new SettingsDialog (store, [safe = juce::Component::SafePointer<AssistantPanel> (this)]
        {
            if (auto* p = safe.getComponent())
            {
                p->refreshState();
                p->resized();
            }
        }));
        o.dialogBackgroundColour = colour::panel;
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.componentToCentreAround = getTopLevelComponent();
        o.launchAsync();
    }
}
