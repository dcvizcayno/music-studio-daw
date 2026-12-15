# Run the co-producer on a local model

The co-producer can run on a model on your own computer instead of Claude or Gemini. Your song never leaves the machine,
there is no API key and no usage bill. It works with any server that speaks the OpenAI-compatible chat completions
API with tool calling: **Ollama**, **LM Studio** and **llama.cpp's `llama-server`**. Qwen models are the
recommended choice (ADR-0055).

Local models are smaller than Claude or Gemini 4 Neon, so expect simpler plans and more retries on long, multi-step requests.
Claude and Gemini stay available: switch back in the same settings dialog at any time.

## The one setting that matters: context length

Every request carries the co-producer's instructions and its tools, which are about **12,000 tokens** before your
song and the chat are added. Ollama gives a model only **4,096 tokens of context on GPUs with less than 24 GB**,
and LM Studio often loads models at 4,096 too. With that, the model cannot see its tools and replies with nonsense
or nothing.

**Set the context length to 32768 or more** (65536 for long songs and chats). Music Studio warns you in the chat
when Ollama loaded the model with less context than the request needs.

## Which model for your computer

Sizes are the default (Q4) downloads from the Ollama library in December 2026. Leave a few GB free for the
context: 32K of context adds roughly 2 to 5 GB depending on the model.

| GPU memory (or Mac unified memory) | Model (Ollama name) | Download | What to expect |
| --- | --- | --- | --- |
| 6 to 8 GB | `qwen3.5:4b` | 3.4 GB | Single edits ("make it 90 BPM", "add a bass track"). Struggles with long plans. |
| 10 to 16 GB | `qwen3.5:9b` (the app's default) | 6.6 GB | Good everyday choice: beats, bass lines, mixer changes. |
| 24 GB | `qwen3.5:27b` | 17 GB | Noticeably better at multi-step requests and mix goals. |
| 32 GB and more | `qwen3.6:35b` | 23 GB | The best local results that fit on one large GPU or a 48 GB Mac. |

No GPU: `qwen3.5:4b` runs on the CPU, but a request can take minutes. Below 6 GB, try `qwen3.5:2b`; tool calls
will often need retries. Any other model that lists **tools** as a capability works too (for example `qwen3:8b`
or `qwen2.5:7b`); a model without tool support is refused with a clear message.

Qwen models think before they answer. The co-producer never shows that reasoning, but it takes time; the first
reply after loading a model is also slower while the model loads into memory.

## Ollama (recommended)

### Windows

1. Download and install Ollama from <https://ollama.com/download>. It starts in the system tray.
2. Open **Ollama > Settings** and move **Context length** to 32k or more. (Or run `setx OLLAMA_CONTEXT_LENGTH 32768`
   in a terminal, then quit and reopen Ollama from the tray.)
3. In a terminal: `ollama pull qwen3.5:9b` (or the model for your GPU from the table).

### macOS

1. Download Ollama from <https://ollama.com/download>, move it to Applications and open it.
2. Open **Ollama > Settings** and move **Context length** to 32k or more.
3. In Terminal: `ollama pull qwen3.5:9b`.

### Linux

1. Install: `curl -fsSL https://ollama.com/install.sh | sh` (this installs a systemd service).
2. Raise the context: `sudo systemctl edit ollama`, add these two lines, save, then `sudo systemctl restart ollama`:

   ```
   [Service]
   Environment="OLLAMA_CONTEXT_LENGTH=32768"
   ```

3. `ollama pull qwen3.5:9b`.

Check with `ollama ps` after the first request: the **CONTEXT** column should show 32768 or more, and
**PROCESSOR** should say `100% GPU` for full speed.

## LM Studio

Same steps on Windows, macOS and Linux:

1. Install LM Studio from <https://lmstudio.ai> and open it.
2. In **Discover**, search for a Qwen model (for example "Qwen3.5 9B") and download a version with the hammer
   (tool use) badge.
3. Open the **Developer** tab, load the model and set **Context Length** to 32768 or more in its load settings.
4. Start the server (it listens on `http://localhost:1234`).

## llama.cpp server

Start `llama-server` with tool calling (`--jinja`) and enough context, for example:

```
llama-server --jinja -c 32768 -m path/to/Qwen-model-Q4_K_M.gguf
```

It listens on `http://localhost:8080`. Avoid strong KV cache quantization (such as `-ctk q4_0`): llama.cpp's own
documentation notes it can badly hurt tool calling.

## Connect Mr Music Studio (Named Profiles, Discovery & Manual Model IDs)

![Co-Producer AI Connections with a local model](screenshots/27-co-producer-local-model.png)

Open the shared **Co-Producer AI Connections** editor from either **Co-Producer → Settings** (gear icon or header profile switcher pill) or **Setup → Co-Producer → Manage AI connections...**:

1. **Create or select a named profile** (`New`, `Duplicate` without copying secrets, `Rename`, `Delete`, `Set default`). You can keep separate profiles for Anthropic Claude, Google Gemini, Ollama, LM Studio, llama.cpp, and any OpenAI-compatible server and switch between them in one click from the Co-Producer header.
2. **Choose the provider tab** and verify the server address (`http://127.0.0.1:11434/v1` for Ollama, `http://127.0.0.1:1234/v1` for LM Studio, `http://127.0.0.1:8080/v1` for llama.cpp, or your custom base URL). If you accidentally paste a full endpoint such as `.../v1/chat/completions`, click **Use suggested base URL**.
3. **Discover or enter any model ID:**
   - Click **Refresh models** to fetch available models from the server (works for Claude, Gemini, and OpenAI-compatible servers) and filter them in **Browse models**.
   - Or type/paste any exact model ID directly into **Model ID (manual)** (for example `studio/voice:v2` or a newly released Claude/Gemini preview ID). A failed refresh, a `404` on `/models`, or restarting the app **never** overwrites your chosen model ID. Unlisted IDs display a `Not listed · Test manually` badge without changing your text.
4. **Verify safely before saving:**
   - **Test connection** checks endpoint reachability and credentials with a lightweight metadata request.
   - **Test model & tools** runs an explicit, isolated synthetic generation + mock `ping_tool` round trip. It sends **zero** song data, chat history, or live song tools (cloud providers may bill a few tokens).
   - **Verification states:** `Configured` (saved, untested) · `Reachable` (endpoint responded) · `Models listed` (catalog fetched) · `Text only` (text works, tool calling failed/unsupported — song edits unavailable) · `Tools verified` (ready for song editing) · `Failed` (expand **Show details** or click **Copy diagnostics** for secret-free metadata).
5. **Manage credentials cleanly:**
   - API keys are encrypted at rest (DPAPI on Windows; `0700`/`0600` user-only permissions on macOS/Linux) or can be marked **Session only (cleared on exit)**.
   - `ANTHROPIC_API_KEY` and `GEMINI_API_KEY` environment variables work automatically when no stored key is saved and are never written to disk.
   - Click **Remove key** on any provider (including local/custom servers) to clear only that profile's stored/session key. Changing a custom server's host/origin requires re-entering the key before connecting so credentials are never sent to an unintended server.
6. Click **Save** (keeps current active profile) or **Save & use** (activates immediately), then ask for something small first, such as `"Make a 4-bar beat at 90 BPM"`.

Stop cancels a request or connection test at once, even while the model is still thinking. Switching profiles resets the live wire conversation so prior chat or song state never leaks to another endpoint, while your saved song chats remain in the song history.

## Privacy and network rules

- Requests go only to the address in the settings. By default only this computer is accepted (`localhost`,
  `127.x.x.x`, `::1`); anything else is refused before a byte is sent.
- To use a model server on another computer on your network, turn on **Allow a server on another computer**.
  The song's structure then travels over your network, unencrypted unless the address starts with `https://`.
  On macOS a plain `http://` address on another computer is blocked by the system's App Transport Security; use
  `https://` or run the server on this Mac.
- The API key field is optional and only needed if your server asks for one. It is stored like the Anthropic key:
  in the app's settings file, readable only by you on macOS and Linux.
- No telemetry, no usage reports. Music Studio only asks the server for a reply, for its model list, and (Ollama
  only) for the context length it loaded the model with.

## Troubleshooting

| What you see | What to do |
| --- | --- |
| "Could not reach your model server" | Start Ollama (tray icon), LM Studio's server, or `llama-server`, and check the port. |
| "Ollama has no model called ..." | Run the `ollama pull` command it shows, or pick a model with **Check server**. |
| "... cannot call tools" | That model has no tool support. Use a Qwen model from the table. |
| "The model sent an empty reply", odd answers, or the context warning | Raise the context length to 32768 or more (see above). |
| "Retrying: ..." lines in the tool details | Normal for small models: the tool explained the mistake and the model tries again. If it keeps failing, use a larger model, Claude or Gemini 4 Neon. |
| Very slow | The model does not fit in GPU memory (`ollama ps` shows a CPU share). Pick a smaller model or a smaller context. |
