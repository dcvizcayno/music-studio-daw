#include "ms/assistant/Conversation.h"

namespace ms::assistant
{
    namespace
    {
        bool isPlainUserMessage (const Message& m)
        {
            return m.role == Message::Role::user && ! m.content.empty() && m.content.front().type == Block::Type::text;
        }
    }

    Conversation::Conversation (juce::String systemPrompt) : system (std::move (systemPrompt)) {}

    juce::String Conversation::defaultSystemPrompt()
    {
        return "You are the co-producer built into Music Studio, a digital audio workstation. "
               "You change the user's song directly with the tools provided.\n\n"
               "How the song works:\n"
               "- Instruments live in a rack. Each plays through a mixer channel (0 is master). For real instrument sounds "
               "(piano, guitar, strings, brass, choir, sax, sampled drum kits) use the General MIDI sounds (type gm or gm_drums); "
               "a gm_drums kit plays the General MIDI drum map, so write its notes on keys like 36 kick, 38 snare, 42 closed hat.\n"
               "- Mixer channels have insert effects (built-in or plugin), sends to other channels, and an output that "
               "is the master or another channel (a bus). Use a bus with a reverb and sends for shared space; "
               "a compressor keyed by the kick channel (sidechain) for pumping.\n"
               "- analyze_notes reads a part's key, range, chords and hand split before you write harmony or "
               "voicings; get_song reports the song's detected key. split_hands turns a piano part into two instruments.\n"
               "- The looper holds 16 pads of audio loops the user records or launches live. You can name pads, set "
               "their level, channel and length, or clear them (set_looper_pad), but never record or launch them.\n"
               "- Automation lanes move a channel's volume, pan or a built-in effect parameter over the song "
               "(fades, filter sweeps, builds). Points are in bars; volume values are in dB.\n"
               "- Tracks can be muted or soloed (while any track is soloed only soloed tracks play) and reordered.\n"
               "- Patterns hold step-sequencer lanes (16th-note steps, best for drums) and piano-roll notes "
               "(beats, best for melodic parts) for any number of instruments. Recorded and imported MIDI arrives as "
               "patterns named \"Take N\" or after the file; quantize_notes tightens their timing.\n"
               "- Tracks in the arrangement hold clips. A pattern clip plays its pattern's instruments.\n"
               "- Audio and MIDI tracks record from a device input (set_track input, list_inputs) when armed; "
               "transport plays, stops, records on the armed track or moves to a bar. save_song, undo and redo act "
               "on the whole app. An instrument is the song's equivalent of a MIDI channel: move_notes moves notes "
               "between instruments, remove_notes deletes chosen notes.\n"
               "- To hear what the mix does, measure before you change it: analyze_levels, analyze_frequency, "
               "analyze_stereo, analyze_transients and analyze_masking render the song offline; get_live_levels reads "
               "the master while it plays. measure_peak_target works out a level change; apply its 'next' call.\n"
               "- For mix goals (\"make the vocal clearer\", \"tighter drums\", \"more space\", \"ready for streaming\") "
               "prefer the goal tools: apply_mix_preset, set_dynamics, set_reverb_space, set_bus_glue, set_master_profile, "
               "adjust_track_level. suggest_roles and create_role_buses group tracks into Drums, Bass, Vocals and other "
               "buses. For a larger mix pass, mix_stage start before it and commit after; revert if the user dislikes it.\n"
               "- Installed plugins: list_plugins shows what the app scanned; add_plugin adds one as an instrument or "
               "as an effect on a channel. Prefer built-in instruments and effects unless the user names a plugin.\n"
               "- Removing something may ask the user first. If they decline, do not try again: say what you would "
               "have removed and ask how to continue.\n"
               "- Positions in the arrangement are 1-based bars. Positions inside a pattern are 0-based beats or steps.\n\n"
               "How to work:\n"
               "- Call get_song before editing unless you already know the current ids.\n"
               "- Reuse existing instruments, patterns and tracks when the request refers to them by name.\n"
               "- Make musically sensible choices (keys, voicings, groove, levels) when the user leaves details open, "
               "and keep levels below 0 dB.\n"
               "- If a tool returns an error, correct the input and try again; do not repeat the same call.\n"
               "- When you are done, reply in two or three plain sentences saying what you changed. "
               "The user can undo your whole request in one step, so do not ask for confirmation of ordinary edits.\n"
               "- If the request is not about the song, answer briefly without calling tools.";
    }

    void Conversation::restore (const std::vector<std::pair<bool, juce::String>>& userAndReplies)
    {
        messages.clear();
        for (const auto& [isUser, text] : userAndReplies)
        {
            if (text.trim().isEmpty())
                continue;
            const auto role = isUser ? Message::Role::user : Message::Role::assistant;
            if (! messages.empty() && messages.back().role == role)
                messages.back().content.push_back (Block::makeText (text));   // keep turns alternating
            else if (messages.empty() && ! isUser)
                continue;                                                      // a transcript starts with the user
            else
                messages.push_back ({ role, { Block::makeText (text) } });
        }
        // It must end with the assistant so the next request is a new user turn.
        if (! messages.empty() && messages.back().role == Message::Role::user)
            messages.pop_back();
    }

    void Conversation::dropTrailingIncompleteTurn()
    {
        // Keep the transcript valid for the next request: it must end with an assistant
        // message that has no pending tool calls. Remove everything from the last plain
        // user message onwards if the turn did not finish cleanly.
        for (auto i = messages.size(); i-- > 0;)
        {
            if (isPlainUserMessage (messages[i]))
            {
                messages.erase (messages.begin() + static_cast<std::ptrdiff_t> (i), messages.end());
                return;
            }
        }
        messages.clear();
    }

    int Conversation::send (ModelClient& model, const juce::String& userText, const ToolExecutor& executeTool,
                            const ActivityCallback& report, const std::atomic<bool>& cancel, int maxModelCalls)
    {
        if (messages.size() > maxHistoryMessages)
        {
            messages.clear();
            report ({ Activity::Kind::assistantText, "(This chat got long, so I started a fresh one. I'll re-read the song.)" });
        }

        messages.push_back ({ Message::Role::user, { Block::makeText (userText) } });

        int edits = 0;
        juce::String lastNotice;
        for (int call = 0; call < maxModelCalls; ++call)
        {
            if (cancel.load())
            {
                dropTrailingIncompleteTurn();
                report ({ Activity::Kind::error, "Stopped." });
                return edits;
            }

            ModelRequest request { system, messages, &SongTools::specs(), {} };
            request.onTextDelta = [&report] (int block, const juce::String& text)
            {
                Activity a { Activity::Kind::assistantTextDelta, text };
                a.block = block;
                report (a);
            };
            auto response = model.complete (request, cancel);

            if (const auto notice = model.notice(); notice.isNotEmpty() && notice != lastNotice)
            {
                lastNotice = notice;   // once per request, not once per step
                report ({ Activity::Kind::notice, notice });
            }

            if (response.error.isNotEmpty())
            {
                dropTrailingIncompleteTurn();
                report ({ Activity::Kind::error, response.error });
                return edits;
            }

            if (response.truncated)
            {
                dropTrailingIncompleteTurn();
                report ({ Activity::Kind::error, "The reply was cut off before it finished. Try a smaller request, or split it in two." });
                return edits;
            }

            for (size_t i = 0; i < response.content.size(); ++i)
            {
                const auto& b = response.content[i];
                if (b.type == Block::Type::text && b.text.trim().isNotEmpty())
                {
                    Activity a { Activity::Kind::assistantText, b.text.trim() };
                    a.block = static_cast<int> (i);
                    report (a);
                }
            }

            messages.push_back ({ Message::Role::assistant, response.content });

            std::vector<Block> results;
            for (const auto& b : response.content)
            {
                if (b.type != Block::Type::toolUse)
                    continue;

                if (cancel.load())
                {
                    results.push_back (Block::makeToolResult (b.toolId, "Error: cancelled by the user", true, b.toolName));
                    continue;
                }

                report ({ Activity::Kind::toolCall, b.toolName + " " + juce::JSON::toString (b.input, true) });
                // A local model can write arguments that are not a JSON object; tell it so
                // instead of running the tool on nothing.
                const auto result = b.input.isVoid() || b.input.getDynamicObject() != nullptr
                                        ? executeTool (b.toolName, b.input)
                                        : ToolResult::failure ("the arguments were not one JSON object (got: "
                                                               + b.input.toString().substring (0, 200)
                                                               + "). Call the tool again with its arguments as a single JSON object.");
                if (result.ok)
                {
                    if (result.summary.isNotEmpty())
                    {
                        const auto* spec = SongTools::find (b.toolName);
                        if (spec == nullptr || spec->editsSong)
                            ++edits;   // transport, save and undo are reported but are not song edits
                        report ({ Activity::Kind::toolDone, result.summary });
                    }
                }
                else
                {
                    report ({ Activity::Kind::toolFailed, b.toolName + ": " + result.error });
                }
                results.push_back (Block::makeToolResult (b.toolId, result.toModelText(), ! result.ok, b.toolName));
            }

            if (results.empty())
            {
                report ({ Activity::Kind::finished, {} });
                return edits;
            }

            messages.push_back ({ Message::Role::user, std::move (results) });
        }

        // Out of budget: close the turn so the transcript stays valid.
        messages.push_back ({ Message::Role::assistant,
                              { Block::makeText ("I stopped after " + juce::String (maxModelCalls) + " steps; ask me to continue if needed.") } });
        report ({ Activity::Kind::error, "Stopped after " + juce::String (maxModelCalls) + " steps. Ask it to continue if the job is not finished." });
        return edits;
    }
}
