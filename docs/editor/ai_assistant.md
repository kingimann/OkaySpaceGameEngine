# The AI chat (Connect to Claude > AI Agent)

> **What this is:** the guide to the editor's AI chat: what it shows, its settings, the API key, and how it works.
>
> **Status:** new 2026-12-05 (branch `claude2/ai-assistant`); tested on Linux with fakes; not run on Windows.

A chat with Claude inside the editor. Ask it questions about your game, or ask it to do things in the editor ("add a
cube at 0,2,0"). It uses the editor's automation commands (`docs/engine/automation.md`), so every change it makes is a
normal Undo step.

Where: **View > Automation Link** opens the **Connect to Claude** window; the chat is its **AI Agent** tab. The other tab,
**Claude apps**, is unchanged (the link switch, Set up Claude Desktop, Copy Claude Code command).

## What you see

- **Chats** on the left (hide them with `<< Chats`). Each chat keeps its own conversation. Right-click a chat to rename
  or delete it. **New chat** starts an empty one.
- **Messages** as bubbles: yours on the right, Claude's on the left. Claude's text appears as it is written. Bold,
  italic, `code`, headings, bullet and numbered lists, quotes and code blocks are drawn; every code block has a
  **Copy code** button.
- Under each reply: the **steps** Claude took (folded or open; click the line to switch), and a **token line**
  (input, cached, output, and a price estimate on the API key path, or "on your Claude plan").
- Buttons on messages: **Copy** (the whole message), **Edit** (on your questions: takes the question and everything
  after it back into the input box), **Retry** (on the last reply: asks again), **Undo this reply** (takes back every
  change the reply made).
- **The input box** at the bottom: Enter sends, Shift+Enter makes a new line (Settings can switch to Ctrl+Enter). While
  Claude works, the Send button becomes **Stop**. If an object is selected, a `[ ] Selected: <name>` chip appears; tick
  it to tell Claude which object you mean.
- **Permission card**: when Claude wants to change something and "Ask before every change" is on, a card shows what it
  wants to do in plain words with **Allow**, **Allow all this chat** and **Deny** (and **Details** for the exact command).

## Settings (the Settings button, top right)

| Group | Settings |
|---|---|
| Connection | Claude Code (your Claude plan) or API key; Check again; paste and save a key, Forget key |
| Model and replies | model (list or any id), reply length (Short / Normal / Detailed); API key only: effort (`low` by default; "model default" is medium on claude-opus-5-5), max output tokens, temperature (off by default: Claude 4.7 and newer refuse it), show text as it is written |
| Custom instructions | text added to every message of every chat |
| Tools and permissions | Claude may: Only chat / Look (read-only) / Look and change; Ask before every change or Auto; Allow scripts without asking; Load tools only when needed (tool search, API key, on by default); which tool groups are offered (Scene and objects; Play, physics and navigation; Animation and modeling; Scripts and visual scripts; Project, files and builds; Game UI; Everything else); step limit; API key: cost limit ($1.00), token limit (200,000), answer size (8,000 characters) |
| Look | text size, Enter sends, show times, show steps open, show tokens per reply |
| History | save chats on this computer (on by default), Clear all chats |

Settings are saved in the editor's per-user folder (`ai_chat_settings.txt`), chats in `ai_chats/` next to it (one JSON
file per chat). Neither is ever written into a project, and the API key is never in either.

## The API key

Only typed into Settings (Connection > API key > Save key), or set as an environment variable before the editor
starts: `OKAY_AI_API_KEY` (checked first) or `ANTHROPIC_API_KEY`. A saved key is kept for this computer's user only, in
`<config>/automation/anthropic_key.txt`, protected with DPAPI (`CryptProtectData`) on Windows and file mode 0600
elsewhere. It is sent only in the request header; never logged, never in a chat file, never handed to Claude Code (the
child program's environment has `OKAY_AI_API_KEY`, `ANTHROPIC_API_KEY` and `ANTHROPIC_AUTH_TOKEN` removed).

## How it works

- **Follow-ups.** API key: the chat's history is sent again with each message (the agent keeps it between messages; a
  chat reopened after a restart sends its text turns). Claude Code: the chat stores Claude Code's session id and the next
  message runs `claude -p ... --resume <id>`; Retry and Edit run `--resume <id before that message> --fork-session`.
- **Streaming.** API key: `stream: true` and the server-sent events are read as they arrive (`okay::http::SendStream`,
  our own HTTP client, WinHTTP on Windows), assembled by `chat::StreamAssembler` (text, tool input JSON, thinking
  blocks with their signatures, usage). Claude Code: `--include-partial-messages` gives the same events as `stream_event`
  lines. Tools have `eager_input_streaming`; a tool input that is not valid JSON is answered with an error result.
- **Code.** `engine/include/okay/Automation/Chat.hpp` (the chat model, the SSE parser, the stream assembler, the Markdown
  parser, chat files, settings), `ChatLayout.hpp` (the bubbles' text layout, window-free and tested), `Agent.hpp` (follow-ups, streaming, usage per message), `editor/AutomationEditor.cpp`
  (`EditorAgent::Send / Retry / EditMessage / SyncReply`), `editor/AutomationPanel.cpp` (the window). Written from the
  WHATWG server-sent events spec, Anthropic's public Messages API and streaming docs, Claude Code's public CLI
  reference and CommonMark; no SDK and no copied code.

## Why it lagged, and what changed

Measured in the code (not guessed):

1. `claude auth status` (starting a program, one to several seconds) ran on the frame when the window opened and again
   on **every Run**. Now it runs once on an `EngineJobs` worker (`CheckBackendsAsync`), and a message only re-checks when
   Claude Code was not signed in.
2. The saved key file was read and decrypted (DPAPI on Windows) **every frame** to decide what to show. Now at most every
   30 seconds, and right after Save / Forget.
3. Looking for `okay.exe` on disk (several file checks) and Claude Desktop's settings path ran **every frame**. Now once.
4. The whole log was wrapped with `TextWrapped` every frame. Now each message is parsed and laid out once per change
   (cached by its revision, the width and the text size), and only messages in the visible part of the list are drawn.

All network and Claude Code reading was already on workers; the frame only reads the chat model.

## Why one question cost ~265,000 tokens, and what changed

1. **Counted several times.** Claude Code sends one `assistant` event per content block, and each repeats the whole
   message's usage; the result event has the run's total. The old code added them all. Now usage is counted once per
   message id and the result's total replaces the sum (`chat::UsageTally`). In the test run, the old way would count
   1,070 + the result; the right number is 840.
2. **Every command sent as a tool on every request** (99 tools on the API key path in the test build). Now only the groups and the mode the chat
   allows are offered (`ChatSettings::ToolAllowed`; the MCP server's `tools/list` follows the same rule for Claude Code
   through the gate's `offer`). "Only chat" sends no tools at all (and gives Claude Code no MCP server).
3. **A long system prompt** asking for a plan every time. Now a short chat prompt; a plan only for multi-step tasks.

Request sizes, measured with `Agent::RequestBody()` for the question "hello" (`ctest -R automation` prints them;
tokens are bytes / 4, a rough guide):

| Tools offered | Bytes | About tokens | Tools |
|---|---|---|---|
| all (the old way) | 60,238 | 15,059 | 99 |
| scene group only | 24,394 | 6,098 | 43 |
| look only | 21,482 | 5,370 | 42 |
| chat only | 1,316 | 329 | 0 |
| tool search (the default now) | 62,390 sent; 1,283 read up front | 15,597 sent; about 320 read up front | 99 deferred + the search tool |

With tool search every definition is still in the request body (62,390 bytes), but the model reads only the part that
is not deferred (1,283 bytes: the system prompt, the question and the search tool) until it searches; each search then
loads a few definitions (5 by default). Measured 2026-12-06 with `ctest -R automation`; how the API bills the deferred
definitions and its own tool-search instructions is not measured (needs a real API call).

These are one request each. A task that runs many steps sends one request per step, so the old cost grew with
every step; Claude Code's own system prompt and tools are not in these numbers. Cache reads are shown apart in the token line, because
they cost a tenth of normal input.

## Token-saving defaults (round 5)

The owner asked that the agent not use a lot of tokens. On the API key path these are now the defaults; each one is a
setting, so the old behaviour is one click away.

| What | Now | Was | Setting |
|---|---|---|---|
| Tools | tool search: every allowed tool is sent with `"defer_loading": true` after one tool that is not deferred, the Messages API's tool search tool (`tool_search_tool_bm25_20251119`). Claude searches and loads only the tools it needs | every allowed tool's full description on every request | Tools and permissions > Load tools only when needed |
| Effort | `low` (not sent to models that refuse effort: Claude Haiku 4.5, Sonnet 4.5 and older; `xhigh` is sent as `high` to the 4.6 models, and `xhigh` / `max` as `high` to Opus 4.5) | the model's default (medium on claude-opus-5-5) | Model and replies > Effort |
| A command's answer | cut at 8,000 characters, with `(cut: N more characters; ask for a narrower query)` | 60,000 | Answer size (characters) |
| Run limits | 200,000 tokens, $1.00 (the token limit counts every input token, cached ones too; the price estimate counts a cache read at a tenth of the input price and a cache write at 1.25 times) | 600,000 tokens, $3.00 | Token limit, Cost limit ($) |
| Long chats | at the start of a follow-up, if the history is over about 40,000 tokens (bytes / 4), the answers older than the last 3 tool calls become `(old result removed to save tokens)` | everything kept | (always on; `AgentSettings::trimHistoryTokens`, 0 = never) |

How caching fits in. Each request sends `"cache_control": {"type": "ephemeral"}` at the top level, so the API caches the
request's prefix: the tools, the system prompt and the earlier messages. The next request reads that prefix at a tenth
of the price, but only if its bytes are exactly the same. So the tool list is sorted by name and built the same way
every time, the system prompt does not change inside a chat, and earlier messages are never rewritten while a reply is
running. `test_automation` checks this: three requests in a row (a tool call, its answer, a follow-up) start with
byte-identical tools, system and earlier messages.

Removing old answers is the one exception, and it is a trade: it rewrites the history once, so that one request pays
to write the cache again, and in return every later request carries a much smaller history. It happens only when a
follow-up starts (never in the middle of a reply's tool calls), and a second pass over an already trimmed history
changes nothing, so it is not repeated on every turn. When it trims, it also takes out Claude's earlier thinking blocks:
the API ties each thinking block to the exact history it was written after, and an edited history must not replay
them (on some models that request is refused). Within one long reply the history is not trimmed; the API's own
server-side tool-result clearing would do that and is not used yet.

Tool search is used only on models that have it (Claude Opus 4.5, Sonnet 4.5, Haiku 4.5 and newer, per the tool search
page of the API docs); on older ids the tools are sent all loaded.

A streamed answer that ends without its `message_stop` event (the connection dropped) is not used: nothing in it runs
(a tool call in it may have lost part of its input), and the reply says the answer was cut off.

Tool search notes. The deferred tools are still in the request body (so the bytes above barely change), but the model
does not read them until it searches; a search loads a few tool descriptions into the conversation. The API refuses a
request in which every tool is deferred, which is why the search tool itself is never deferred. Claude Code (your
plan) is not affected by these API settings: it has its own tool loading.

## Not done

- Not run on Windows; no real Anthropic API call and no real Claude Code was used (tests use a fake server and a fake
  `claude` program). DPAPI use is the existing `WriteSecretFile` code, unchanged.
- A chat reopened after a restart on the API key path sends only the text of its turns (tool calls are not replayed).
- No image attachments and no search in chats.
- Tool search, effort `low` and the trimmed history were tested only against the fake server: no real request has
  checked that the API accepts them for each model in the list, or how much a real question costs now (unverified).
