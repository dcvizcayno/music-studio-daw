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

## Connect Music Studio

![Co-producer settings with a local model](screenshots/27-co-producer-local-model.png)

1. Open the Co-producer panel (Ctrl+Shift+Space) and click the gear icon, or **Set up the co-producer**.
2. Under **Runs on**, choose **Local model on this computer**.
3. Pick your server: **Ollama** (`http://localhost:11434/v1`), **LM Studio** (`http://localhost:1234/v1`) or
   **llama.cpp server** (`http://localhost:8080/v1`).
4. Click **Check server**. The model list fills in from the server; pick your model (for Ollama, for example
   `qwen3.5:9b`).
5. Click **Save**, then ask for something small first, such as "Make a 4-bar beat at 90 BPM".

Stop cancels a request at once, even while the model is still thinking.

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
