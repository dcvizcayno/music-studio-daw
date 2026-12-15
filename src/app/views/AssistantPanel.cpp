#include "AssistantPanel.h"

#include "../AnalysisTools.h"
#include "../Secrets.h"

#include <algorithm>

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

        // Keys an earlier version wrote as plain text are encrypted on first start (audit H8).
        bool moved = false;
        for (const auto* key : { "apiKey", "geminiApiKey", "localApiKey" })
            if (secrets::needsMigration (*props, key))
            {
                secrets::write (*props, key, props->getValue (key));
                moved = true;
            }
        if (moved)
            secrets::save (*props);
    }

    juce::File AssistantSettingsStore::file() const { return props->getFile(); }

    bool AssistantSettingsStore::keyFromEnvironment() const
    {
        return secrets::read (*props, "apiKey").isEmpty()
            && juce::SystemStats::getEnvironmentVariable ("ANTHROPIC_API_KEY", {}).isNotEmpty();
    }

    bool AssistantSettingsStore::geminiKeyFromEnvironment() const
    {
        return secrets::read (*props, "geminiApiKey").isEmpty()
            && juce::SystemStats::getEnvironmentVariable ("GEMINI_API_KEY", {}).isNotEmpty();
    }

    bool AssistantSettings::ready() const
    {
        if (provider == Provider::local)
            return local.baseUrl.trim().isNotEmpty() && local.model.trim().isNotEmpty();
        if (provider == Provider::gemini)
            return gemini.apiKey.isNotEmpty();
        return claude.apiKey.isNotEmpty();
    }

    std::unique_ptr<as::ModelClient> AssistantSettings::makeClient() const
    {
        if (provider == Provider::local)
            return std::make_unique<as::LocalModelClient> (local);
        if (provider == Provider::gemini)
            return std::make_unique<as::GeminiClient> (gemini);
        return std::make_unique<as::AnthropicClient> (claude);
    }

    juce::String AssistantSettings::caption() const
    {
        if (provider == Provider::local)
            return as::LocalModelClient (local).displayName()
                 + (local.checkUrl().isEmpty() && ! local.allowRemote ? "  ·  stays on this computer" : "  ·  song structure only, no audio");
        if (provider == Provider::gemini)
            return as::GeminiClient (gemini).displayName() + "  ·  song structure only, no audio";
        return as::AnthropicClient (claude).displayName() + "  ·  song structure only, no audio";
    }

    AssistantSettings AssistantSettingsStore::load() const
    {
        AssistantSettings all;
        const auto prov = props->getValue ("provider");
        if (prov == "local")
            all.provider = AssistantSettings::Provider::local;
        else if (prov == "gemini")
            all.provider = AssistantSettings::Provider::gemini;
        else
            all.provider = AssistantSettings::Provider::claude;

        auto& s = all.claude;
        s.apiKey = secrets::read (*props, "apiKey");
        if (s.apiKey.isEmpty())
            s.apiKey = juce::SystemStats::getEnvironmentVariable ("ANTHROPIC_API_KEY", {});
        const auto model = props->getValue ("model", s.model);
        if (as::AnthropicSettings::models().contains (model)) s.model = model;
        const auto effort = props->getValue ("effort", s.effort);
        if (as::AnthropicSettings::efforts().contains (effort)) s.effort = effort;

        auto& g = all.gemini;
        g.apiKey = secrets::read (*props, "geminiApiKey");
        if (g.apiKey.isEmpty())
            g.apiKey = juce::SystemStats::getEnvironmentVariable ("GEMINI_API_KEY", {});
        const auto gModel = props->getValue ("geminiModel", g.model);
        if (as::GeminiSettings::models().contains (gModel)) g.model = gModel;
        const auto gThinking = props->getValue ("geminiThinking", g.thinkingLevel);
        if (as::GeminiSettings::thinkingLevels().contains (gThinking)) g.thinkingLevel = gThinking;

        auto& l = all.local;
        l.baseUrl = props->getValue ("localBaseUrl", l.baseUrl);
        l.model = props->getValue ("localModel", l.model);
        l.apiKey = secrets::read (*props, "localApiKey");
        l.allowRemote = props->getBoolValue ("localAllowRemote", false);
        return all;
    }

    void AssistantSettingsStore::save (const AssistantSettings& all)
    {
        const auto& s = all.claude;
        const juce::String provName = all.provider == AssistantSettings::Provider::local  ? "local"
                                    : all.provider == AssistantSettings::Provider::gemini ? "gemini"
                                                                                          : "claude";
        props->setValue ("provider", provName);
        secrets::write (*props, "apiKey", s.apiKey.trim());
        props->setValue ("model", s.model);
        props->setValue ("effort", s.effort);
        secrets::write (*props, "geminiApiKey", all.gemini.apiKey.trim());
        props->setValue ("geminiModel", all.gemini.model);
        props->setValue ("geminiThinking", all.gemini.thinkingLevel);
        props->setValue ("localBaseUrl", all.local.baseUrl.trim());
        props->setValue ("localModel", all.local.model.trim());
        secrets::write (*props, "localApiKey", all.local.apiKey.trim());
        props->setValue ("localAllowRemote", all.local.allowRemote);
        secrets::save (*props);   // the keys are credentials: see Secrets.h
    }

    bool AssistantSettingsStore::option (const juce::String& key, bool fallback) const
    {
        return props->getBoolValue (key, fallback);
    }

    void AssistantSettingsStore::setOption (const juce::String& key, bool value)
    {
        props->setValue (key, value);
        secrets::save (*props);
    }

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
        Worker (AssistantPanel& p, const AssistantSettings& s, juce::String request)
            : juce::Thread ("Co-producer"), panel (&p), client (s.makeClient()), text (std::move (request)) {}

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
        loadSongChats();
    }

    AssistantPanel::~AssistantPanel()
    {
        studio.removeListener (this);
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

    bool AssistantPanel::ready() const { return demoReady || store.load().ready(); }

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

        const auto settings = store.load();
        if (! settings.ready())
        {
            showSettings();
            return;
        }

        if (worker != nullptr)
            worker->stopThread (1000);

        clearModelFixes();
        lastRequest = text;
        log->add (user, text);
        log->working = true;
        log->relayout();
        scrollToEnd();
        checkpointTaken = false;
        streaming.clear();
        requestGeneration = studio.songGeneration();

        worker = std::make_unique<Worker> (*this, settings, text);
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

    void AssistantPanel::offerInstalledModels()
    {
        const auto settings = store.load();
        if (settings.provider != AssistantSettings::Provider::local || demoReady)
            return;
        // Ask the user's own model server (the address they chose) which models it has.
        juce::Thread::launch ([local = settings.local, safe = juce::Component::SafePointer<AssistantPanel> (this)]
        {
            juce::StringArray models;
            const auto problem = as::LocalModelClient::listModels (local, models, 3000);
            juce::MessageManager::callAsync ([safe, local, models, problem]
            {
                auto* panel = safe.getComponent();
                if (panel == nullptr || panel->isBusy() || problem.isNotEmpty())
                    return;
                const auto wanted = local.model.trim();
                if (models.contains (wanted))
                    return;   // the model is there: the error was something else
                panel->clearModelFixes();
                const bool ollama = local.baseUrl.contains (":11434");
                for (int i = 0; i < juce::jmin (3, models.size()); ++i)
                {
                    auto* b = panel->modelFixes.add (new juce::TextButton ("Use " + models[i]));
                    b->setTooltip ("Switch the co-producer to " + models[i] + ", which this server has, and send the request again");
                    b->onClick = [safe, name = models[i]]
                    {
                        auto* p = safe.getComponent();
                        if (p == nullptr)
                            return;
                        auto all = p->store.load();
                        all.local.model = name;
                        p->store.save (all);
                        p->studio.setMessage ("Co-producer now uses " + name);
                        const auto again = p->lastRequest;
                        juce::MessageManager::callAsync ([safe, again]
                        {
                            if (auto* q = safe.getComponent())
                            {
                                q->clearModelFixes();
                                q->repaint();   // the caption names the model
                                q->send (again);
                            }
                        });
                    };
                }
                if (ollama && wanted.isNotEmpty())
                {
                    auto* b = panel->modelFixes.add (new juce::TextButton ("Copy: ollama pull " + wanted));
                    b->setTooltip ("Copies the command that downloads " + wanted + ". Run it in a terminal, then send the request again");
                    b->onClick = [safe, wanted]
                    {
                        juce::SystemClipboard::copyTextToClipboard ("ollama pull " + wanted);
                        if (auto* p = safe.getComponent())
                            p->studio.setMessage ("Copied: ollama pull " + wanted + ". Run it in a terminal, then send again.");
                    };
                }
                for (auto* b : panel->modelFixes)
                {
                    b->setColour (juce::TextButton::buttonColourId, colour::control);
                    b->setColour (juce::TextButton::textColourOffId, colour::text);
                    panel->addAndMakeVisible (b);
                }
                panel->resized();
            });
        });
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
            case K::error:      streaming.clear(); log->add (failure, a.text); offerInstalledModels(); break;   // keep what streamed before it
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
        store.setOption ("showToolDetails", show);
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
                      "It runs on Claude with your own Anthropic API key, on Google Gemini with your own Google AI Studio key, "
                      "or on a model on this computer (Ollama, LM Studio or llama.cpp). Nothing is sent until you set it up "
                      "and send a request. Cloud providers receive the song's structure (names, notes, steps, mixer settings); "
                      "audio never leaves your computer. A local model keeps everything here.",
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
        g.drawText (settings.caption(),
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

    // ------------------------------------------------------------------------- settings dialog
    namespace
    {
        class SettingsDialog final : public juce::Component
        {
        public:
            SettingsDialog (AssistantSettingsStore& st, std::function<void()> changed) : store (st), onChanged (std::move (changed))
            {
                const auto all = store.load();
                const auto& s = all.claude;
                const auto& g = all.gemini;
                const auto fromEnv = store.keyFromEnvironment();
                const auto geminiFromEnv = store.geminiKeyFromEnvironment();

                provider.addItemList ({ "Claude (your Anthropic API key)",
                                        "Gemini (your Google AI Studio API key)",
                                        "Local model on this computer (Ollama, LM Studio, llama.cpp)" }, 1);
                const int initialIndex = all.provider == AssistantSettings::Provider::local  ? 2
                                       : all.provider == AssistantSettings::Provider::gemini ? 1
                                                                                             : 0;
                provider.setSelectedItemIndex (initialIndex, juce::dontSendNotification);
                provider.onChange = [this] { showProvider(); };

                // Claude
                key.setPasswordCharacter (static_cast<juce::juce_wchar> (0x2022));
                key.setText (fromEnv ? juce::String() : s.apiKey, false);
                key.setTextToShowWhenEmpty (fromEnv ? "Using ANTHROPIC_API_KEY from the environment" : "sk-ant-...", colour::textFaint);
                const juce::StringArray modelNames { "Claude Opus 5.5 (best results)", "Claude Sonnet 5.5 (faster, cheaper)", "Claude Haiku 5.5 (fastest, cheapest)" };
                model.addItemList (modelNames, 1);
                model.setSelectedItemIndex (juce::jmax (0, as::AnthropicSettings::models().indexOf (s.model)), juce::dontSendNotification);
                effort.addItemList ({ "Quick", "Balanced", "Thorough" }, 1);
                effort.setSelectedItemIndex (juce::jmax (0, as::AnthropicSettings::efforts().indexOf (s.effort)), juce::dontSendNotification);
                getKey.setURL (juce::URL ("https://console.anthropic.com/settings/keys"));
                getKey.setFont (font (type::label), false, juce::Justification::centredLeft);

                // Gemini
                geminiKey.setPasswordCharacter (static_cast<juce::juce_wchar> (0x2022));
                geminiKey.setText (geminiFromEnv ? juce::String() : g.apiKey, false);
                geminiKey.setTextToShowWhenEmpty (geminiFromEnv ? "Using GEMINI_API_KEY from the environment" : "AIza...", colour::textFaint);
                const juce::StringArray geminiModelNames { "Gemini 4 Neon (flagship reasoning)", "Gemini 4 Carbon (frontier)", "Gemini 4 Hydrogen (fast)" };
                geminiModel.addItemList (geminiModelNames, 1);
                geminiModel.setSelectedItemIndex (juce::jmax (0, as::GeminiSettings::models().indexOf (g.model)), juce::dontSendNotification);
                geminiThinking.addItemList ({ "Low", "Medium (Balanced)", "High (Thorough)", "Extra (Deepest)" }, 1);
                geminiThinking.setSelectedItemIndex (juce::jmax (0, as::GeminiSettings::thinkingLevels().indexOf (g.thinkingLevel)), juce::dontSendNotification);
                getGeminiKey.setURL (juce::URL ("https://aistudio.google.com/apikey"));
                getGeminiKey.setFont (font (type::label), false, juce::Justification::centredLeft);
                hasStoredClaudeKey = ! fromEnv && s.apiKey.isNotEmpty();
                hasStoredGeminiKey = ! geminiFromEnv && g.apiKey.isNotEmpty();

                // Local
                const auto& presets = as::LocalModelSettings::presets();
                for (size_t i = 0; i < presets.size(); ++i)
                    server.addItem (presets[i].name, static_cast<int> (i) + 1);
                server.addItem ("Other server", static_cast<int> (presets.size()) + 1);
                server.onChange = [this] { pickPreset(); };
                baseUrl.setText (all.local.baseUrl, false);
                baseUrl.setTextToShowWhenEmpty ("http://localhost:11434/v1", colour::textFaint);
                baseUrl.onTextChange = [this] { matchPreset(); };
                matchPreset();
                localModel.setEditableText (true);
                localModel.setText (all.local.model, juce::dontSendNotification);
                localModel.setTextWhenNothingSelected ("qwen3.5:9b");
                localKey.setPasswordCharacter (static_cast<juce::juce_wchar> (0x2022));
                localKey.setText (all.local.apiKey, false);
                localKey.setTextToShowWhenEmpty ("Only if your server asks for one", colour::textFaint);
                allowRemote.setToggleState (all.local.allowRemote, juce::dontSendNotification);
                checkServer.onClick = [this] { check(); };
                status.setColour (juce::Label::textColourId, colour::textDim);
                status.setFont (font (type::caption));
                status.setJustificationType (juce::Justification::topLeft);
                status.setMinimumHorizontalScale (1.0f);

                for (auto* e : { &key, &geminiKey, &baseUrl, &localKey })
                {
                    e->setFont (monoFont (type::label));
                    e->setIndents (space::sm, space::sm);
                }

                save.onClick = [this] { apply (false); };
                removeKey.onClick = [this] { apply (true); };
                cancel.onClick = [this] { close(); };
                confirmRemovals.setToggleState (store.option ("confirmRemovals", true), juce::dontSendNotification);

                for (juce::Component* c : std::initializer_list<juce::Component*> { &provider, &key, &model, &effort, &getKey,
                                                                                    &geminiKey, &geminiModel, &geminiThinking, &getGeminiKey,
                                                                                    &server, &baseUrl, &localModel, &checkServer, &status,
                                                                                    &localKey, &allowRemote,
                                                                                    &confirmRemovals, &save, &removeKey, &cancel })
                    addChildComponent (c);
                for (juce::Component* c : std::initializer_list<juce::Component*> { &provider, &confirmRemovals, &save, &cancel })
                    c->setVisible (true);
                showProvider();
            }

            ~SettingsDialog() override { alive->store (false); }

            /** With a local model chosen, asks the server for its models at once, so the list is
                ready and a model the server does not have is replaced by one it has. */
            void checkOnOpen()
            {
                if (isLocal() && localSettings().checkUrl().isEmpty())
                    check (true);
            }

            /** Screenshots: show one provider's fields without saving anything. */
            void preview (bool local)
            {
                provider.setSelectedItemIndex (local ? 2 : 0, juce::dontSendNotification);
                showProvider();
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                g.setColour (colour::textDim);
                g.setFont (font (type::label, Weight::medium));
                for (const auto& [text, area] : labels)
                    g.drawText (text, area, juce::Justification::centredLeft);

                juce::AttributedString s;
                const auto note = isLocal()
                                      ? "Requests go only to the server above. With a server on this computer, nothing leaves it. "
                                        "Settings are stored in " + store.file().getFileName() + ". Requests send the song's structure, never audio."
                                  : isGemini()
                                      ? "The key is stored only on this computer, in " + store.file().getFileName()
                                            + ", and is sent only to generativelanguage.googleapis.com. Usage is billed to your Google AI account. "
                                              "Requests send the song's structure, never audio."
                                      : "The key is stored only on this computer, in " + store.file().getFileName()
                                            + ", and is sent only to api.anthropic.com. Usage is billed to your Anthropic account. "
                                              "Requests send the song's structure, never audio.";
                s.append (note, font (type::caption), colour::textFaint);
                juce::TextLayout layout;
                layout.createLayout (s, static_cast<float> (noteArea.getWidth()));
                layout.draw (g, noteArea.toFloat());
            }

            void resized() override
            {
                labels.clear();
                constexpr int x = 24, w = 432, row = 30;
                int y = 20;
                const auto label = [&] (const juce::String& text, int lx, int lw)
                {
                    labels.push_back ({ text, { lx, y, lw, 16 } });
                };

                label ("Runs on", x, 200);
                y += 20;
                provider.setBounds (x, y, w, row);
                y += row + space::lg;

                if (isClaude())
                {
                    label ("Anthropic API key", x, 300);
                    y += 20;
                    key.setBounds (x, y, w, 32);
                    y += 32 + space::xs;
                    getKey.setBounds (x - 4, y, 300, 22);
                    y += 22 + space::md;
                    label ("Model", x, 200);
                    label ("Depth", 248, 180);
                    y += 20;
                    model.setBounds (x, y, 212, row);
                    effort.setBounds (248, y, 188, row);
                    y += row + space::md;
                }
                else if (isGemini())
                {
                    label ("Gemini API key", x, 300);
                    y += 20;
                    geminiKey.setBounds (x, y, w, 32);
                    y += 32 + space::xs;
                    getGeminiKey.setBounds (x - 4, y, 300, 22);
                    y += 22 + space::md;
                    label ("Model", x, 200);
                    label ("Thinking", 248, 180);
                    y += 20;
                    geminiModel.setBounds (x, y, 212, row);
                    geminiThinking.setBounds (248, y, 188, row);
                    y += row + space::md;
                }
                else
                {
                    label ("Server", x, 150);
                    label ("Address", 184, 200);
                    y += 20;
                    server.setBounds (x, y, 150, row);
                    baseUrl.setBounds (184, y, w - 160, row);
                    y += row + space::md;
                    label ("Model", x, 200);
                    y += 20;
                    localModel.setBounds (x, y, w - 128, row);
                    checkServer.setBounds (x + w - 120, y, 120, row);
                    y += row + space::xs;
                    status.setBounds (x - 4, y, w + 4, 34);
                    y += 34 + space::xs;
                    label ("API key (optional)", x, 300);
                    y += 20;
                    localKey.setBounds (x, y, w, row);
                    y += row + space::xs;
                    allowRemote.setBounds (x - 4, y, w + 4, 28);
                    y += 28;
                }

                confirmRemovals.setBounds (x - 4, y, w + 4, 28);
                y += 28 + space::md;
                noteArea = { x, y, w, 48 };
                y += 48 + space::md;
                removeKey.setBounds (x, y, 110, 32);
                cancel.setBounds (232, y, 96, 32);
                save.setBounds (340, y, 96, 32);
                y += 32 + space::lg;
                if (getHeight() != y)
                    setSize (480, y);
            }

        private:
            bool isClaude() const { return provider.getSelectedItemIndex() == 0; }
            bool isGemini() const { return provider.getSelectedItemIndex() == 1; }
            bool isLocal() const  { return provider.getSelectedItemIndex() == 2; }

            void showProvider()
            {
                const auto claude = isClaude();
                const auto gemini = isGemini();
                const auto local = isLocal();
                for (juce::Component* c : std::initializer_list<juce::Component*> { &key, &model, &effort, &getKey })
                    c->setVisible (claude);
                for (juce::Component* c : std::initializer_list<juce::Component*> { &geminiKey, &geminiModel, &geminiThinking, &getGeminiKey })
                    c->setVisible (gemini);
                for (juce::Component* c : std::initializer_list<juce::Component*> { &server, &baseUrl, &localModel, &checkServer, &status,
                                                                                    &localKey, &allowRemote })
                    c->setVisible (local);
                removeKey.setVisible (claude || gemini);
                removeKey.setEnabled (claude ? hasStoredClaudeKey : hasStoredGeminiKey);
                if (local && status.getText().isEmpty())
                    status.setText ("Start your model server, then press Check server to list its models.", juce::dontSendNotification);
                if (getWidth() == 0)
                    setSize (480, 480);
                resized();
                if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                    w->setContentComponentSize (getWidth(), getHeight());
                repaint();
            }

            void pickPreset()
            {
                const auto& presets = as::LocalModelSettings::presets();
                const auto i = server.getSelectedItemIndex();
                if (i < 0 || i >= static_cast<int> (presets.size()))
                {
                    baseUrl.grabKeyboardFocus();
                    return;
                }
                baseUrl.setText (presets[static_cast<size_t> (i)].baseUrl, false);
                if (juce::String (presets[static_cast<size_t> (i)].exampleModel).isNotEmpty() && localModel.getText().trim().isEmpty())
                    localModel.setText (presets[static_cast<size_t> (i)].exampleModel, juce::dontSendNotification);
                status.setText ({}, juce::dontSendNotification);
                showProvider();
            }

            void matchPreset()
            {
                const auto& presets = as::LocalModelSettings::presets();
                auto index = static_cast<int> (presets.size());
                for (size_t i = 0; i < presets.size(); ++i)
                    if (baseUrl.getText().trim().trimCharactersAtEnd ("/") == presets[i].baseUrl)
                        index = static_cast<int> (i);
                server.setSelectedItemIndex (index, juce::dontSendNotification);
            }

            as::LocalModelSettings localSettings() const
            {
                as::LocalModelSettings l;
                l.baseUrl = baseUrl.getText().trim();
                l.model = localModel.getText().trim();
                l.apiKey = localKey.getText().trim();
                l.allowRemote = allowRemote.getToggleState();
                return l;
            }

            void check (bool pickInstalled = false)
            {
                checkServer.setEnabled (false);
                status.setText ("Checking " + baseUrl.getText().trim() + " ...", juce::dontSendNotification);
                juce::Thread::launch ([settings = localSettings(), alive = alive, safe = juce::Component::SafePointer<SettingsDialog> (this), pickInstalled]
                {
                    juce::StringArray models;
                    auto problem = as::LocalModelClient::listModels (settings, models);
                    juce::MessageManager::callAsync ([safe, alive, problem, models, settings, pickInstalled]
                    {
                        auto* d = safe.getComponent();
                        if (d == nullptr || ! alive->load())
                            return;
                        d->checkServer.setEnabled (true);
                        if (problem.isNotEmpty())
                        {
                            d->status.setText (problem, juce::dontSendNotification);
                            return;
                        }
                        const auto current = d->localModel.getText();
                        d->localModel.clear (juce::dontSendNotification);
                        d->localModel.addItemList (models, 1);
                        d->localModel.setText (current, juce::dontSendNotification);
                        if (models.isEmpty())
                            d->status.setText ("The server is running but has no models. In Ollama run: ollama pull qwen3.5:9b", juce::dontSendNotification);
                        else if (pickInstalled && ! models.contains (current.trim()))
                        {
                            d->localModel.setText (models[0], juce::dontSendNotification);
                            d->status.setText ((current.trim().isEmpty() ? juce::String ("No model was chosen")
                                                                         : "\"" + current.trim() + "\" is not on this server")
                                                   + ", so " + models[0] + " is selected. Pick another of its " + juce::String (models.size())
                                                   + (models.size() == 1 ? " model" : " models") + " if you like, then Save.", juce::dontSendNotification);
                        }
                        else if (current.trim().isNotEmpty() && ! models.contains (current.trim()))
                            d->status.setText ("Connected. \"" + current.trim() + "\" is not on this server: pick one of its "
                                                   + juce::String (models.size()) + " models from the list.", juce::dontSendNotification);
                        else
                            d->status.setText ("Connected. The server has " + juce::String (models.size())
                                                   + (models.size() == 1 ? " model." : " models."), juce::dontSendNotification);
                    });
                });
            }

            void apply (bool forget)
            {
                auto all = store.load();
                all.provider = isLocal()  ? AssistantSettings::Provider::local
                             : isGemini() ? AssistantSettings::Provider::gemini
                                          : AssistantSettings::Provider::claude;

                auto& s = all.claude;
                s.apiKey = (forget && isClaude()) ? juce::String() : key.getText().trim();
                if (! (forget && isClaude()) && s.apiKey.isEmpty() && store.keyFromEnvironment())
                    s.apiKey = {};   // keep using the environment variable
                s.model = as::AnthropicSettings::models()[juce::jmax (0, model.getSelectedItemIndex())];
                s.effort = as::AnthropicSettings::efforts()[juce::jmax (0, effort.getSelectedItemIndex())];

                auto& g = all.gemini;
                g.apiKey = (forget && isGemini()) ? juce::String() : geminiKey.getText().trim();
                if (! (forget && isGemini()) && g.apiKey.isEmpty() && store.geminiKeyFromEnvironment())
                    g.apiKey = {};   // keep using the environment variable
                g.model = as::GeminiSettings::models()[juce::jmax (0, geminiModel.getSelectedItemIndex())];
                g.thinkingLevel = as::GeminiSettings::thinkingLevels()[juce::jmax (0, geminiThinking.getSelectedItemIndex())];

                if (isLocal())
                {
                    const auto l = localSettings();
                    if (const auto problem = l.checkUrl(); problem.isNotEmpty())
                    {
                        status.setText (problem, juce::dontSendNotification);
                        return;
                    }
                    if (l.model.isEmpty())
                    {
                        status.setText ("Enter a model name, for example qwen3.5:9b, or press Check server.", juce::dontSendNotification);
                        return;
                    }
                    all.local = l;
                }

                store.save (all);
                store.setOption ("confirmRemovals", confirmRemovals.getToggleState());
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
            std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
            std::vector<std::pair<juce::String, juce::Rectangle<int>>> labels;
            juce::Rectangle<int> noteArea;
            bool hasStoredClaudeKey = false;
            bool hasStoredGeminiKey = false;

            juce::ComboBox provider;
            juce::TextEditor key;
            juce::ComboBox model, effort;
            juce::HyperlinkButton getKey { "Get a key in the Anthropic Console", {} };

            juce::TextEditor geminiKey;
            juce::ComboBox geminiModel, geminiThinking;
            juce::HyperlinkButton getGeminiKey { "Get a key in Google AI Studio", {} };

            juce::ComboBox server, localModel;
            juce::TextEditor baseUrl, localKey;
            juce::TextButton checkServer { "Check server" };
            juce::Label status;
            juce::ToggleButton allowRemote { "Allow a server on another computer" };

            juce::ToggleButton confirmRemovals { "Ask before the co-producer removes anything" };
            juce::TextButton save { "Save" }, removeKey { "Remove key" }, cancel { "Cancel" };
        };
    }

    juce::Image AssistantPanel::settingsSnapshot (bool local)
    {
        SettingsDialog dialog (store, {});
        dialog.preview (local);
        return dialog.createComponentSnapshot (dialog.getLocalBounds(), true, 1.0f);
    }

    void AssistantPanel::showSettings()
    {
        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Co-producer settings";
        auto* dialog = new SettingsDialog (store, [safe = juce::Component::SafePointer<AssistantPanel> (this)]
        {
            if (auto* p = safe.getComponent())
            {
                p->clearModelFixes();
                p->refreshState();
                p->resized();
            }
        });
        dialog->checkOnOpen();   // a local server lists its models straight away
        o.content.setOwned (dialog);
        o.dialogBackgroundColour = colour::panel;
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.componentToCentreAround = appMainWindow() != nullptr ? appMainWindow() : getTopLevelComponent();
        launchDialogOnActiveMonitor (o, this);
    }
}
