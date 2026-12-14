# Automation (design note)

Internal record of the Automation system: one table of commands that outside programs (scripts, tests, AI agents
through MCP) run to operate the engine and the editor. Owner's request of 2026-11-28 ("an Engine Automation API and
MCP server ... similar to how Blender exposes its internal functionality through its Python API").

## What it is

- `engine/include/okay/Automation/Automation.hpp` - the **Registry** of `Command`s (name such as `scene.hierarchy`,
  summary, parameters, result shape, error codes, flags, handler), the `Host` they act on, and the one call path
  `Registry::Run`: unknown names, parameters that do not fit the schema, editor-only commands on a host without the
  editor, edits while Play runs and C++ exceptions all become a structured `Error {code, message, details}`.
- Every command that changes the scene has the `Undoable` flag: `Run` wraps the handler in `Host::BeginEdit` /
  `EndEdit`, which on the editor host are `EditorState::PushUndo` / `CommitUndo`, so one command is one entry of
  the editor's own Undo history (visual script file edits ride along as `EditorState::AttachUndoFiles`).
- `Mcp.hpp` serves the table as MCP tools (JSON-RPC 2.0; initialize, ping, tools/list, tools/call; text, image and
  structured content). Tool names are command names with `.` as `_`.
- `Link.hpp` is how `okay mcp` reaches a running editor: 127.0.0.1 only, a fresh 32-byte token from the operating
  system each time, written with the port to a file only this user can read (`LinkInfoPath()`), off unless the person
  ticks View > Automation Link (remembered in the editor's per-user `automation_link.txt`). Commands run on the
  editor's main thread between frames (`oked::automation::LinkFrame`, polled once a frame, never waits).
- Asset files a command writes (materials, timelines) go through `WriteAssetText`, which hands the old and new text to
  `Host::RecordFileEdit`; the editor host ties them to the command's undo step (`EditorState::AttachUndoFiles`).
- Hosts: `oked::automation::EditorHost` (`editor/AutomationEditor.hpp`) around an `EditorState`. The running editor
  uses its own; `okay mcp --headless` and `okay automation` make one with no window. So a command does the same thing
  in both, through the same editor code.

## Ops: every menu item a command (round 2, owner 2026-11-28)

Blender makes every UI action an operator (`bpy.ops`) that Python calls the way the UI does. Here the menus are data
(`MenuBarModel.hpp` and the models built on it), so `editor/AutomationOps.cpp` reads them and adds one `op.<item id>`
per Item and Toggle, plus `op.list` and `op.run`. Decisions:
- Same code as the click: the running editor installs its own menu functions in `Hooks()` (main.cpp's `RunMenuAction`,
  `HierRowAction`, `HierEmptyAction`, `RunUIMenuItem`, `SceneAddRun`, the toggles' flags and the states that grey items
  out). The scene actions those share were moved out of main.cpp into `editor/MenuActions.cpp`, which the headless host
  runs too. Everything else (windows, dialogs, UI builders) answers `unavailable` headless.
- A greyed-out item is refused with the menu's own reason; nothing is refused for Play by the table (the menu decides).
- A dialog never waits: its op says so, takes the parameter that does it without one (`path`, `name`, `discard`, by
  running the matching command) or answers `needs_ui`. `op.file.exit` is refused.
- An item that only repeats a richer command is an alias of it (`Registry::AddAlias`), not a second handler.
- The toolbar and the Scene view's tools are drawn by hand, not from a model, so they are not ops yet.

## script.run (round 2)

Like Blender MCP's run-Python: OkayScript, Lua or JavaScript inside the host, on the engine's own runtimes and their own
sandboxes (nothing is added to them but `automation_call`). Output is what the run logged; the value is Lua's and
JavaScript's top-level `return` or OkayScript's `result`; errors keep the script's own line numbers (the code added
around the script starts on its first line and follows its last); a budget stops a runaway (OkayScript's new
`okayscript::StepBudget` counts every loop turn and call, off for game scripts); one undo step (`EditorHost` opens an
undo group around a command). Safety: only through the agent-started stdio server and the token-protected editor link;
the editor writes "Automation ran a script (N lines, language)" in its Console; View > Automation Link's "Allow
scripts from Automation" is on by default (owner's yes) and remembered with the link setting.

## Connect to Claude (round 2)

`okay mcp` with no `--project` finds the open editor from its link file, so one Claude entry serves every project;
with none open it says so and ends (with `--project` it works headless). View > Automation Link opens the Connect to
Claude panel (`editor/AutomationPanel.cpp`): the switches, "Set up Claude Desktop" (`shared/ClaudeConnect.hpp`: adds or
updates only `mcpServers.okayspace`, keeps the rest, `.bak` first, refuses broken JSON, writes only on the click),
"Copy Claude Code command" and a status line.

## Who asked, the history and the emergency stop

Every caller says who it is in `RunOptions::caller`: `mcp` (an outside AI client through `okay mcp` or the link), `chat`
(the editor's AI chat), `cli` (`okay automation`), `editor` (a person's button), `""` (the engine itself, a test).
`Registry::Run` records each top-level run (a command run by a command is not recorded again) in a ring of the newest 1,000:
the caller, the command, its parameters (cut to 400 characters), whether it worked, the error and the time it took.
`automation.history` reads it with filters. Changing commands of a host with a project are also appended to
`<project>/.okaylogs/automation.jsonl` (one JSON object a line; past 2 MB the file becomes `automation.1.jsonl`), so the
record outlives the session.

`automation.stop` is the emergency stop: it cancels every running job and, until a person resumes, `Registry::Run` refuses
every `Mutates` command from every caller with `refused`, naming who stopped it and why. Looking still works, and so do the
`undo.*` commands, so what an AI did can be taken back. `automation.resume` is refused for AI callers (`mcp`, `chat`); the AI
panel's "Stop all automation" and "Resume" run the same two commands as `editor`. The table's history and stop live in one
shared block, so a copy of the table cannot hide a run or lift a stop.

## Long commands: jobs (round 3)

A command that can take long (a real `build.run`, `play.step` of more than 30 frames, `light.bake`, `nav.bake`) calls
`Call::StartJob` with a `Job`: an object whose `Step` does a few milliseconds of work (or looks whether its worker on
`okay::EngineJobs()` is done) and returns. `Registry::Run(..., RunOptions{background})` decides what that means:
- `background` false (okay automation call, scripts, tests): the job runs to its end inside the call, as before.
- `background` true (MCP, the link, the AI agent): the answer is `{job, state: "running"}` at once and the host's
  `JobTable` (`Host::jobs()`) holds it. Whoever serves commands pumps the table: `McpServer::Pump` (once a frame in the
  editor, about 8 ms for all sessions; between lines over stdio), the AI agent's `Tick`. So the editor's frame never waits
  for a long command.
- `job.status`, `job.cancel`, `job.list` read and stop jobs. A cancelled job stops at its next slice; a job that ignores
  the request is ended by the table as `cancelled`.
- MCP: a `tools/call` whose command became a job is answered when the job ends; with `_meta.progressToken` the server
  sends `notifications/progress` (progress only goes up; total and a message when known); `notifications/cancelled`
  cancels the job and its answer is never sent (as the spec says). In a batch the job is waited for (one reply holds the
  batch). `okay mcp` reads standard input without waiting while jobs run (`select` on POSIX, `PeekNamedPipe` on Windows),
  and its bridge to the editor passes lines both ways at once, so a cancellation reaches the editor mid-job.
- `build.run` runs `okaycli::Main` on an `EngineJobs` worker: its messages come back line by line (`Io::sink`) as progress,
  and cancelling sets `Io::cancel`. The light bake (`SceneLightBake`, moved out of main.cpp so the Scene settings button and
  the command run one copy) bakes a few objects per slice into copies and writes them all at the end as one undo step.

## MCP resources and prompts (round 3)

Resources (`resources/list`, `resources/read`; unknown URI: error -32002): `okay://scene/hierarchy` (scene.hierarchy
deep), `okay://scene/problems` (scene.validate), `okay://project/files` (asset.list, where the okay commands are in the
table), `okay://console/log` (log.read), `okay://commands` (Markdown reference from the table). Each runs the command
that already does the work. `resources/templates/list` is empty; subscriptions are not offered. Prompts (`prompts/list`,
`prompts/get`, a missing required argument is -32602): `build_level` (description, style), `fix_validation`, `playtest`
(goal), `tidy_hierarchy`.

## The toolbar and the Scene view's tools (round 3)

`editor/ToolbarModel.hpp` holds the tool state (Move / Rotate / Scale, snap and its grid step, world or local gizmo axes);
main.cpp's `g_tool`, `g_snap`, `g_snapSize` and `g_gizmoLocal` are references into it, so the toolbar, the W/E/R keys and
the ops change the same flags. Its entries are the "toolbar" menu of the ops: `op.tools.move | rotate | scale`,
`op.tools.snap`, `op.tools.local`, `op.toolbar.pause`, `op.toolbar.step`; `op.toolbar.play`, `op.toolbar.stop` and
`op.toolbar.build` are aliases of `play.start`, `play.stop` and `op.file.build`. `editor.tools` reads or sets them all at
once (with the grid step). The toolbar is still drawn by hand in main.cpp (it reads the model's state).

## AI Agent (round 3)

`okay/Automation/Agent.hpp`: a person types a task, Claude plans it and does it with the same commands, in this process
(no MCP round trip). The Messages API (`POST /v1/messages`, `x-api-key`, `anthropic-version: 2023-06-01`) with every
command as a tool (the per-menu-item ops are left out: `op.list` / `op.run` reach them), tool_use blocks run here and
answered with tool_result blocks (all of one turn in one user message; the assistant turn sent back unchanged), until the
model ends its turn. Default model `claude-opus-5-5` (changeable); for the models that have it the request asks for the
server-side refusal fallback (`fallbacks: "default"` with its beta header); the whole request is marked for prompt
caching. The request goes through `AgentTransport`: the real one is `okay::http::Send` (our own HTTP client, WinHTTP on
Windows) on an `EngineJobs` worker, so nothing waits; tests use a fake one.
- The key: `ANTHROPIC_API_KEY`, else the per-user file `<config>/automation/anthropic_key.txt` written with
  `WriteSecretFile` (DPAPI on Windows, 0600 elsewhere). Never in the project, never logged, only in the request header.
- "Ask before changing anything": every command with the Mutates flag waits for Allow / Allow all / Skip (a skip goes
  back to the model as an error result). Looking around never waits. `script.run` always asks unless "Allow scripts
  without asking" is ticked. "Auto": no asking, within the step limit (default 40 commands), the token limit (600,000)
  and the cost limit ($3, from the list price table in `AgentPrices`).
- Each command is one undo step (the table's own rule); the agent counts the steps each command made
  (`Host::UndoCount`), and "Undo this run" runs `undo.undo` with that count, refusing if the history changed since.
- Stop drops the request and cancels a running job. A long command runs as a job between ticks.
- Two ways to reach Claude (owner, 2026-12-01: "run on the person's Claude plan"): **Claude Code (your Claude plan)**,
  the default whenever a signed-in Claude Code is found on the computer, and **API key**. The Claude Code backend
  (`AgentBackend::ClaudeCode`, `editor/AutomationClaudeCode.cpp`) finds `claude` (OKAY_CLAUDE_CODE for tests, PATH,
  `~/.local/bin`, `~/.claude/local`; on Windows `%USERPROFILE%\.local\bin\claude.exe`, or node with the npm package's
  `cli.js` since okay starts no shell for a `.cmd`), asks `claude auth status` (exit 0 = signed in), and runs
  `claude -p <task> --output-format stream-json --verbose --mcp-config <okay mcp --editor --session-tag T>
  --strict-mcp-config --tools "" --allowedTools mcp__okayspace --permission-mode dontAsk --max-turns <step limit>
  --append-system-prompt <ours>` through okay's process starter (okaycli::Child), with ANTHROPIC_API_KEY and
  ANTHROPIC_AUTH_TOKEN taken out of its environment (the person's key never reaches it; nothing is written to disk: the
  MCP config is passed as a string). Its stream-json events become the same plan, step lines and summary; Stop ends the
  program; the step limit is its --max-turns; the cost line says "on your Claude plan". The Automation Link is turned on
  for the run. Claude Code cannot ask the panel, so "Ask before changing anything" works in the editor: `okay mcp
  --session-tag` tells the link which run a connection belongs to, and the link's McpServer holds a changing call from
  that connection in an `ApprovalGate` (as a job) until the person clicks Allow, Allow all or Skip. "Undo this run" counts
  the undo steps the run made, as for the API backend. Not installed, not signed in and plan-limit messages are said in
  plain words. Written from Claude Code's public CLI reference only (flags, stream-json, `auth status`); nothing of it is
  copied or shipped.
- What the person sees is in plain words: `Agent::Describe` turns a call into a sentence ("Create a cylinder called
  "Pillar NE" at 4, 1, 4"; other commands: their summary and their parameters), used by the approval card (with a
  Details switch for the exact parameters) and the step log. The task box wraps and grows to six lines; Enter adds a
  line, Ctrl+Enter runs. The settings fold away while a run goes on.
- Only what the commands return is sent (and pictures they made); the person's files are not read by the agent.
- Where: the "AI Agent" tab of the Connect to Claude window (View > Automation Link; `editor/AutomationPanel.cpp` draws
  `TheEditorAgent()` from AutomationEditor.cpp, ticked once a frame by `LinkFrame`), and `okay agent "<task>" --project P`
  (`--ask` for y/n on the terminal, `--save`, `--json`, `--endpoint` for a test server). With no key the panel explains
  how to connect, and points at Claude Desktop / Claude Code through `okay mcp` as the other way.

## AI chat (round 4)

The AI Agent tab became a chat (owner, 2026-12: "the chat like a real ai chat", "the chat lags"). Guide:
`docs/editor/ai_assistant.md`. In short:
- `okay/Automation/Chat.hpp` (new, no window code, tested by `test_ai_chat`): `SseParser` (the WHATWG server-sent events
  rules: fields, CR / LF / CRLF, comments, chunks split anywhere), `StreamAssembler` (the Messages API's stream events
  into one message: text, `input_json_delta` tool inputs, thinking with its signature, usage, error events),
  `UsageTally` (usage once per message id; a total replaces the sum), `Conversation` / `ChatStore` (one JSON file per
  chat in the per-user `ai_chats/`, written to a temp file and renamed; ids checked so a file name cannot escape the
  folder), `PrepareRetry` / `PrepareEdit`, `ParseMarkdown` (the CommonMark subset the window draws), `ChatSettings`
  (reply length, instructions, temperature, effort, streaming, text size, send key, history, tool mode and groups).
- `Agent`: `Continue` (a follow-up in the same conversation; a dangling tool_use gets error results first), `SetHistory`,
  `SetResume`, `replyText`, `usage`, `revision`. The API path streams (`AgentHttpRequest::stream`, `okay::http::SendStream`,
  `RequestOptions::onBodyData`; the bytes go to the agent through a SpinLock-guarded buffer) and offers only the tools
  `ChatSettings::ToolAllowed` lets through (none in "Only chat"), with `eager_input_streaming`; a tool input that is not
  JSON gets an `INVALID_JSON` error result. The Claude Code path adds `--include-partial-messages`, `--resume`,
  `--fork-session`, gives no MCP server in "Only chat", and the link's `tools/list` / `tools/call` follow
  `ApprovalGate::offer` for the run's session tag.
- `okay/Automation/ChatLayout.hpp` (header only, tested by `test_ai_chat` with a fixed-width measure): a reply laid out at a
  width into positioned runs (words, bold / italic / code spans, list dots and numbers, quote bars, code boxes and lines,
  rules), the code blocks' places for Copy code, and where the text ends. The window measures with its font, caches the
  layout per message revision, width and text size, and only replays it when drawing.
- A shorter system prompt; a plan only for multi-step tasks; replies in Markdown.
- `OKAY_AI_API_KEY` is read before `ANTHROPIC_API_KEY` and is also kept out of Claude Code's environment.
- `OKAY_AI_CHAT_OPEN=1` opens the window when the editor starts.

## AI chat: fewer tokens, faster, shows its progress (round 7, owner 2026-12-11)

Owner: "That AI inside the editor uses too many tokens, make it more advanced so it works faster, shows its progress and
uses less tokens." Measured first with a fake Messages API (`automation` "AI agent token use"): a scripted 22-request
build (look, look up shapes, place a group, check, three screenshots, seven single edits, a follow-up). Where the tokens
went before: the system prompt about 1,900 tokens on every request (about 36% of all input), the growing conversation the
rest; command answers carried a `{"ok":true,"data":...}` wrapper, float noise (`-1.100000023841858`), empty child lists and
the same long renderer note on every screenshot. What changed (all in `Agent`, on by default):
- **Measured per request** (`AgentRequestStats`, `requestStats()`, `EstimateRequest`, `TokenReport`): instructions, loaded
  tool definitions (deferred ones are not read), conversation, pictures (width x height / 750 from the PNG header), cleared
  answers, the API's own usage and the wait. The chat shows it as the token line's tooltip; `okay agent` prints it.
- **Compact answers, sized before they are first sent** (`ResultText`, `compactResults`, `resultItems`): data only, numbers
  to 4 decimals, no empty `children`, a long text already sent in the reply written as a short note, lists over 50 cut
  with how many more. Nothing already sent is edited later.
- **Caching**: the system prompt is one text block with its own `cache_control` breakpoint (the tools and prompt stay
  cached even when the conversation after them changes), plus the top-level automatic breakpoint for the conversation.
- **No history edits during a reply.** Claude's thinking blocks are tied to the exact history before them (the Messages
  API's history-editing check on Claude Opus 5.5), so the old mid-reply picture pruning could make them invalid. Old
  answers and pictures are now cleared on the API's side (`context_management` with `clear_tool_uses_20250919`, beta
  `context-management-2025-06-27`; trigger `clearOverTokens` 30,000, keep the newest `keepResults` calls and every call
  of the latest turn, `clearAtLeast` 8,000 so the cache is rewritten rarely). Our own trim (old answers, old pictures down
  to `keepImages` = 2, every thinking block) runs only when the next message starts, over `trimHistoryTokens` = 20,000.
- **A shorter world-notes prompt** (`EngineRegistrySummary`): the same facts and tool names, shapes of one size listed
  once, sizes as `1x1x1`.
- **Fewer round trips**: the prompt asks for independent calls in one reply, many edits in one call (`world_build`,
  `world_place`, `automation_batch`) and filters / limits. Calls in one reply already go back in one request; read-only
  calls are not run on threads (the scene is not thread-safe), they share the tick budget.
- **Progress** (`progress()`, `events()`): the plan's numbered items as a checklist, ticked as Claude writes "Step N:"
  (the prompt asks for it), what runs now (with a bar from the job's progress for long commands), time, steps done of
  steps, tokens and cost so far; events in order (started, request, answer, step started / waiting / done / failed /
  skipped, finished). Stop (unchanged) skips the waiting steps and keeps Undo for the run.

Measured (estimate: JSON bytes / 4, pictures by size; not the API's count): the scripted 22-request build read 117,590
tokens before (5,345 a request, the biggest 8,969; system prompt 1,911 a request; command answers 4,477) and 103,837 now
(4,719 a request, the biggest 7,805; system prompt 1,679; answers 3,740): 12% less in all, 16% less in answers. A 30-request
build that looks at the whole scene each time: 546,568 before (biggest request 40,306) and 429,982 now (biggest 28,246),
21% less. Caching changes the price of what is read, not the count: not measurable with the fake API. Not run against the real API or a real Claude Code (Claude Code keeps its own context and caching).

## World building, the engine registry, stability (round 5, owner 2026-12-09)

Audit, decisions and the plan: `docs/design/claude_integration_audit.md`. In short:
- `okay/Scene/WorldBuild.hpp` (`okay::world`, feature map 2.14) holds the functions with no editor and no AI in them;
  `WorldCommands.cpp` wraps them: world.objects / bounds / ground / distance / place / snap_to_ground / scatter / check /
  fix / terrain / water / road / building / street / lighting / build, plus scene.environment and view.get / view.set
  (`Host::SetEditorView`).
- `okay/Automation/EngineRegistry.hpp`: one document from the live tables (commands, editor actions, components,
  script API, kinds, environment, asset kinds, materials), `registry.get`, the snapshot `scripts/okay_registry.json`
  (`test_engine_registry --write`; the `engine_registry` test fails on a name the snapshot lacks), and
  `EngineRegistrySummary`: the world part of the assistant's system prompt and of MCP's instructions.
  The Agent and the MCP server read it through the command table (`Registry::WorldNotes`, set when the engine's
  commands are added), not by calling it: `Agent.cpp` and `Mcp.cpp` stay free of the scene and the meshes, which is
  what lets the OkayScript ports (`okayscript/engine/debug/agent.okay`, `mcp.okay`, `automation.okay`) be compared
  with them alone (`tests/okayscript_compare/interop/debug_*_compare.cpp`). A change to validation, the Agent's
  tick or the MCP texts is made in the port in the same change, or the interop comparison (CI job clang-order) fails.
- `viewport.screenshot`: `frame` + `side`, at most 2048 x 2048 drawn pixels, the picture returned unless `inline` is
  false, PNG and base64 on a worker when the command runs in the background.
- The agent runs a turn's commands a few milliseconds per tick and keeps only the newest pictures in the conversation.
- Numbers that are not finite as a float are refused for every command (`ReadVec3`, `Fits`).

Stage 2 (world-building operations, same day; C2 in the audit): world.terrain (make or reshape the whole map),
world.water, world.road (follows the ground, levels a terrain under it), world.building (parts under one object, door
facing a side or a point), world.street (a row along a road, doors facing it), world.scatter's keep-out (roads,
buildings, water, given areas), world.check's `on_road`, world.lighting (the sun, base light and a picture's dark and
blown-out share, with advice) and world.build (up to 40 of these in one call and one undo step; every step checked
first; a 20 second budget). `object.create` makes `terrain` and `water` with the same engine makers. Scripts have the
same functions as the Okay API's `World` area. A road's SplineMesh is rebuilt when a scene is read, and objects are
numbered over the written ones only (a plant layer's chunks left gaps), so undo and redo (which replay the scene as
text) work over a scene with roads and forests.

## Coding: script files end to end (round 6, owner 2026-12-10)

Owner, 2026-12-10: "I want it to work so well it can model stuff and code." Audit part C3. The `script.*` group grew
from running throw-away code (script.run) to writing the game's own scripts:
- `script.write` (create or replace a file; a new one starts from the starter script), `script.edit` (exact text or
  line ranges, all or none), `script.read` (numbered lines): each change is ONE undo step (the file rides on it through
  `Host::RecordFileEdit`, with the objects that run the file), the answer is a diff (our own line diff: the longest
  common run of lines) and the check. Objects that run the file take the new text (`ScriptComponent::LoadSource`, or
  `HotSwap` while playing); text that does not compile is saved but never replaces a working script on an object.
- `script.check` (moved here from the command-line group; works with no project and on text): the language's own parser
  (`IScriptVM::ValidateAll`, every error with line and column), the API check shared with api.check
  (`CheckOkayApiCalls`: unknown `Okay.<Area>.<name>` names with the nearest real one or the area's calls, argument counts,
  component types, OkayScript functions defined nowhere), another engine's names (`FindRemovedApiUses`), and an event function one
  or two letters off a real hook (`on_clik`). Each problem carries the line's code.
- `script.attach` / `script.detach`: a Script component that runs the file, with per-object settings.
- `play.test` (editor): Play, N frames or seconds with keys, clicks on objects (pressed at the object's middle as the
  main camera sees it, so `Scene::DispatchPointer` sends `on_click`) and the mouse, then the run's errors, warnings and
  script output from the log, the watched objects' position, turn and colour, and Stop. It is play.step's job with a
  report added (one job class).
- The registry's `scriptApi` section lists the hooks too (`hook.on_click` ...); the summary (the assistant's prompt and
  MCP's instructions) teaches write - check - attach - play.test - read - fix, the OkayScript shape (variables, event
  functions, `Okay.<Area>.<name>(args, target)`), every hook and area, and `registry_get {section: scriptApi, filter}`.
- C# goes through the same commands where the build has it (`CreateScriptVM("csharp")`); not built here.

## Modeling things people recognise (round 6)

Audit part C4. `model.build` (parts with real sizes, colours, smooth shading and model.apply steps under one object,
ONE undo step), `model.measure` (sizes from the model's foot, floating parts, mesh checks, the real thing's usual sizes
with `as`), `model.template.make` taking a plain word ("chair", "car", "table lamp": a template's start design or a
built-in recipe; `model.template.list` lists the words), and `viewport.screenshot` `sides` (up to six framed views in one
picture). The prompt teaches block out - measure - look - refine. Geometry the modeling system lacks is listed in the
audit's C4 for the modeling system's own work.

## Inspect, fix and short answers (modeling lane F, 2026-12-11)

`model.inspect` judges a whole model (an object and its part objects) in one read-only call: a score 0..1 and the
problems ordered broken / off / polish, each with where it is by part and the fixing command; `detail` brief (default,
under 1 KB), normal or full. `model.fix` runs the safe fixes (repair, shading, slot colours, unwrap, LODs, collision,
pivot) as one undo step and answers the brief card before and after, plus what it would not change and why. Every
model.* command takes `brief` (counts instead of lists). The MCP prompt `modeling` and the resource `okay://model/guide`
(model.guide's text) teach build in one call, inspect, fix, change one feature, inspect again.

## Recipes as data, parts, features and the modifier stack (modeling lane B, 2026-12-11)

`model.recipe.make` builds a whole model from ONE call: a JSON part graph (`okay/Modeling/Recipe.hpp`) with
parameters (types, ranges, defaults, `vary`), vars, expressions over them and over earlier parts' boxes (`seat.top`),
repeats, conditions, other recipes as parts (`use` / `with`), guided templates as parts, seeded variation
(`rand(lo, hi)` drawn from the seed and the part's id) and per-part `ops` steps that are the part's features. Each part
is an object with its id on its faces (`Mesh::triPart`); the recipe, values, seed and per-part overrides stay on the
model's root (`GameObject::modelRecipe`, scene record `modelrecipe`). `model.recipe.edit` (values, seed, one node's
fields, a new recipe) works it out again and rebuilds only the parts whose signature changed; `run` checks a recipe
without making anything; `list`, `save` (Assets/Recipes/*.okayrecipe), `describe`. A wrong recipe changes nothing and
answers InvalidParams with `details.path` ("parts[3].at[1]"). `model.build` is the same builder (a parts list is a
recipe without parameters; its old parts table is the built-in recipes). `model.part.list / name / select / edit` work
on any model with part names (recipes, guided templates, named faces); the pick rule `{"part": "seat"}` gives
model.apply one part. `model.feature.list / set / remove` change one part's ops step and rebuild only those parts.
`model.modifier.list / add / set / move / remove / apply` drive the Modifiers stack (now also weld, smooth, shrink
wrap, lattice, weighted normals, UV project, triangulate, edge split; smooth, shrink wrap and lattice can be limited to
parts). Not done: a "recipe" modifier (the part builder lives in the editor, so a player could not rebuild it).

## Curves, surfaces from curves, constraints and shape-keeping deform (modeling lane C, 2026-12-11)

`model.curve.make` makes a curve object: a smooth curve through points, straight runs with rounded corners (`fillets`,
exact arcs), an exact circle arc or an exact conic (rational quadratics, `Modeling/Curve.hpp`), moved sideways
(`offset`) or mirrored. It shows as a thin tube and keeps its definition on the object (`GameObject::modelCurve`, scene
record `modelcurve`); `model.curve.edit` moves, adds or removes a point, rounds a corner, offsets or mirrors it, or lays
new fields over it; `model.curve.list` lists the curve objects or gives one's definition. `model.shape` makes surfaces
from curves: `loft` (through sections: point lists, curve objects by name or curve definitions; matched point counts,
smooth in-between rings, closed or open, a section of one point is a tip), `sweep` (a profile along a path on
rotation-minimizing frames, with `twist` and `scales`), `revolve` (with `from` / `to` limits; the cut sides are closed),
`patch` (a four-curve Coons patch) and `skin` (a closed tube over each chain of a stick skeleton, one part per chain).
Faces are four-sided, UVs follow the curve parameters, open ends are capped and the result faces out. The same shapes
are recipe parts (`"shape": "loft"` with the same fields; numbers may be expressions). The ModelOps rows `lattice`,
`cage_deform` (mean value coordinates) and `handle_move` (as-rigid-as-possible) reshape a model and keep its detail;
they are recipe part steps like any row. Constraints: a recipe's `"constraints"` list (distance, gap, on_top, centred,
symmetric, aligned, equal, ratio, height, range) is solved over its top-level parts every time it is worked out, so a
changed parameter keeps them true; a set that cannot be met refuses the recipe with `constraints[i]` and what is off.
`model.constrain` (add, list, remove, solve, clear) keeps the same kinds over any model's part objects, stored on the
root (`GameObject::modelConstraints`, scene record `modelconstraints`); a conflict is refused (code Refused) with each
unmet constraint in `details.unmet` and nothing moves. Not done: constraints over recipe parameters (only part
placements and sizes are solved), constraints between parts inside a used recipe, and surface ops on an existing model
(the surfaces are new shapes).

## Organic modeling and rigging (modeling lane D, 2026-12-11)

`model.rig` gives skin weights by heat diffusion by default (`weights: heat`; Baran and Popovic 2007, our own
cotangent Laplacian and conjugate-gradient solver in `Math/SparseSolve.hpp`), with `distance` and `parts` as
choices, and places skeletons from the shape: `skeleton: quadruped / bird / fish` (slices of the model: feet near
the ground, legs traced up, spine, neck, head and tail traced along it) and `parts` (a machine: wheels turn on their
axles, doors and lids on an edge). `model.rig.test` bends every joint 90 degrees both ways and answers, per joint, the
volume kept by the faces that follow it and the faces that pass through other parts (folds of the joint's own crease
counted apart); nothing is changed. `model.character.make` builds a human, quadruped, bird or fish as one closed model
of four-sided faces from sliders or a preset (`okay/Modeling/Morph.hpp`: our own base meshes and shape targets),
rigged with heat weights and the blending (linear or dual quaternion) that keeps more joints in the test; the
targets stay on the object (BlendShapes), so `model.target.mix` changes them later and `model.target.make` adds one
from another object with the same corners. `model.character.dress` fits a garment (shirt, longsleeve, jacket,
trousers, shorts, boots, hat) over the body's parts as a closed shell with a hem that follows the body's skeleton.
The tree template has a `grown` start (branches by space colonisation). Tested headless on Linux only.

## Surface look: cuts, mask bakes and layered materials (modeling lane E, 2026-12-11)

`model.uv.seams` places an object's picture-wrap cuts by place (`Modeling/UVUnwrap` MarkSeamsByPlace: between parts and
material slots, along edges of `sharp` degrees or sharper and creased edges), then flattens and packs it again: the cuts
the unwrapper adds itself are shortest paths whose edges cost 1x facing down or back and up to 3x in plain view, an
island whose texel density spreads more than 0.25 is split in two by facing (2-means on the face normals) and flattened
again, and each part's islands are packed as one block (islands stood up a quarter turn where that fits the shelf). It
answers the stretched share and density spread before and after. The `unwrap` op does the same by default (`seams:
marked only` for the old way). `model.bake` gains `curvature`, `thickness`, `ids` and `height` maps (saved, not set on
the Mesh Renderer). `model.material` with `preset` or `layers` bakes a layered material (`Modeling/MaterialLayers`): a
base (colour, or the model's own face paint, which then moves into the picture), layers masked by convexity, cavity,
height, facing, thinness, part names and noise laid in space (the engine's NoiseField, Math/Noise.hpp), written to colour,
metal-roughness, normal and AO pictures in Assets and set on the Mesh Renderer. Presets are data in MaterialLayers.cpp.

## The real picture (round 6)

`viewport.screenshot` asks `Host::CaptureView` first: the running editor draws with OkayRenderer
(`ViewCaptureHook()`, set in `editor/main.cpp`; at most 1280 x 720 a view; between frames), with the same view maths as
the software picture (`testing::SceneViewFor`). Headless hosts, bigger pictures and failures use the software renderer;
the answer names the renderer (`renderer` asks for one). Audit part C5. `isolate` draws the framed object alone on
grey (every other Mesh Renderer off while it draws); `compareTo` compares with an earlier picture of the same size
(changed pixels, the changed box, a picture of the change: `testing::CompareImages`).

## Transactions and checkpoints (round 6, Core lane)

Tracker rows C-3 to C-5 (`docs/design/automation_capabilities.md`). `automation.batch`: several commands in one call
as ONE undo step; atomic by default: every step is checked first (it exists, its parameters fit the schema, it can be
undone: `scene.save`, `play.*` and other changing commands without undo are refused unless `atomic` is false), and when
a step fails the steps before it are undone (one Undo of the batch's step). `undo.checkpoint {name}` marks the history;
`undo.rollback {name}` undoes everything after it, refused when the history no longer reaches it (a new scene, steps
undone past it, or more steps than the history keeps). Both are in `editor/AutomationEditor.cpp` on `EditorState`'s undo.

## Scripting tools (round 6, the Scripting lane, owner 2026-12-10)

Deep access to scripts and visual scripts for an outside AI, OkayBuilder, scripts and other programs
(`docs/design/automation_capabilities.md`, section S). Every piece is a command in the one table and calls the system that
does the work:
- **Discovery.** `api.describe` gives one OkayEngine API entry with its whole signature in every language
  (`OkayApiSignature`: `Okay.Transform.move_by(offset: vector, target: object = self) -> none`, `moveBy` in JavaScript,
  `MoveBy` in C#), an area's functions or a hook; any spelling finds it, a wrong one answers with the nearest real name.
  `api.functions` takes a `language` and then adds each entry's name and signature in that language.
- **A call to an API that does not exist is always caught before it runs.** `CheckOkayApiCalls` (okay/Scripting/OkayApi.hpp,
  on the same tokens as `FindRemovedApiUses`) flags, for every language, a name after `Okay.` that the API lacks (with "did
  you mean"), too few or too many arguments (a vector may be three numbers), a component type given as text that no
  component has, and in OkayScript a plain call of a function defined nowhere (not in the script, the language's built-ins
  or the shared table). `api.check` adds the language's own parser (`IScriptVM::ValidateAll`) and lists every API call
  with its place. `script.sandbox` and `script.make_test` refuse a script with check errors unless `check` is false. The
  repository's example game scripts are checked in the test so the check does not cry wolf.
- **Structure and references.** `script.project` scans the project's scripts, graphs, scenes and prefabs: what each script
  defines (functions, hooks), which API functions it calls, which events, stored values, objects, tags, component types,
  prefabs and scenes it names (text arguments of the API calls), its check errors, the scenes that name it and the open
  scene's objects that run it; for graphs their blocks by type, wires, variables and checker errors. `script.impact <name>`
  lists every use of a name (any API spelling, a function, an event, a stored value, an object, a tag, a file, a block
  type) with file and line, where it is defined, and the open scene's objects that run it or carry it: what can break.
- **A controlled place.** `script.sandbox` runs a game script on one object in a scene of its own (empty, or a copy of the
  open scene, which is never changed) through `okay::testing::PlayTest` (deterministic frames, injected keys, the log
  caught): N frames, calls of its functions and keys at given frames, settings applied as the Inspector applies them, a
  step budget per frame (OkayScript's `StepBudget`; Lua and JavaScript per call) and a wall-clock limit between frames.
  The answer: output by frame, each error with its frame, line, the call stack and the variables where it happened (the
  script debugger's stop on errors, `okay/Scripting/ScriptDebug.hpp`, borrowed for the run and given back), the script's
  variables at the end, its object's state and the time per frame. The process-wide store (`Okay.Store.set_global`) is not
  reset between runs; the scene store is new for every run.
- **Profiling.** `profile: true` steps through every statement with the same debugger: statements per function and line
  are exact; times are taken between statements while stepping, so they are slower than a normal run (said in the answer).
- **Tests.** `.okaytest` files are JSON (our own format): the sandbox's parameters (`script` file, `source`, or `module`;
  `frames`, `objects`, `settings`, `input`, `calls` ...) and `expect`: `no_errors`, `global` (equals / above / below, numbers
  within `within`), `output_has` / `output_lacks`, `store`, `call` (a function's answer at the end), `exists`, `active`,
  `position`, `tag` (the script's object or a named one). `script.test` runs files, one inline test, a module's own test or
  every `.okaytest` of the project and answers with each check's wanted and got. `script.make_test` writes a test from a
  clean run (its variables and its object's place at the end), checks that it passes, and is one undo step.
- **Modules.** `script.modules` is one list: the tested OkayScript modules (`engine/src/Automation/ScriptModules.cpp`:
  health, score, pickup, inventory, door, patrol, checkpoint, dialogue trigger; each with its settings, parts, functions,
  events and its own test) and OkayBuilder's rules (`vs.build`). `script.add_module` writes one into the project and, with
  an object, puts it there with its settings and parts, one undo step.
- **Graphs.** `vs.generate` makes a whole graph (or a part beside what is there) in one call: blocks with names of your own,
  typed input values by pin label, wires by pin number or label checked as `vs.connect` checks them (one function,
  `Wire`), laid out in columns along the flow (`VsArrangeBlocks` with OkayBuilder's size estimate); then the graph checker
  runs, and any error on the new blocks refuses the whole call with nothing written. `vs.arrange` lays out a graph;
  `vs.to_script` is the editor's OkayScript export (`CompileToOkayScript`) with its own `api.check`. There is no
  script-to-graph command yet.

## Where the commands live (each calls the system that already does the work)

| Group | File | Calls |
|---|---|---|
| automation, api, script, scene (info, hierarchy, find, validate), object.inspect, component, transform, physics, anim, viewport, log | `engine/src/Automation/EngineCommands.cpp` | ScriptApiRegistry, ScriptBindings (generated classes), PropertyRegistry, Scene, Physics3D/2D, Animator, AnimStateMachine, `testing::RenderSceneToImage` + `ImageWrite` |
| scene (new, open, save, state), object, editor.select, prefab, undo, play, ui | `editor/AutomationEditor.cpp` | EditorState, SceneSerializer, `GetUIScreenRect`, PlayTest's input order |
| model (guide, ops, apply, info, faces, pick, check, shape, template.list / make / set / randomise / check, save, parts, repair, views, compare, bake, lod, collision, separate, rig, material) | `editor/AutomationModeling.cpp` | the table of modeling operations (`modeling::RunModelOp`), read-back (`DescribeFaces`, `PickFaces`, `SummariseMesh`, `CheckMesh`, `RepairMesh`), the Mesh shapes, Guided creation (`guided::Create`, `Regenerate`, `Validate`), Model Files, `FitColliders`, views and outline comparison (`ViewModel`, `CompareSilhouettes`), baking (`BakeTextures`, `BakeVertexAO`), `LODGroup::Generate`, the 3D colliders, `guided::RigObject`, `ProcTexture`; the mesh-only half of each is `oked::automation::modelcmd` (feature map 3.14; what is tested is tracked in `docs/design/automation_capabilities.md`, M and MV) |
| vs (node_types, inspect, create, add_node, connect, set_node, remove_node) | `editor/AutomationVs.cpp` | the Visual Script editor's model (`VsEditGraph`, pin types), `vs::ValidateGraphText` |
| project, scene.list/check, vs.list/check, asset, build, cli.run | `tools/okay-cli/AutomationCli.cpp` | `okaycli::Main` with `--json` (the okay command line's own code) |

| model (guide, ops, apply, info, faces, pick, check, shape, template.list / make / set / randomise / check, save, parts) | `editor/AutomationModeling.cpp` | the table of modeling operations (`modeling::RunModelOp`), read-back (`DescribeFaces`, `PickFaces`, `SummariseMesh`, `CheckMesh`), the Mesh shapes, Guided creation (`guided::Create`, `Regenerate`, `Validate`), Model Files, `FitColliders`; the mesh-only half of each is `oked::automation::modelcmd` (feature map 3.14) |
| vs (node_types, inspect, create, add_node, connect, set_node, remove_node, generate, arrange, to_script) | `editor/AutomationVs.cpp` | the Visual Script editor's model (`VsEditGraph`, pin types), `vs::ValidateGraphText`, `VsArrangeBlocks`, `CompileToOkayScript` |
| project, scene.list/check, script.check, vs.list/check, asset, build, cli.run | `tools/okay-cli/AutomationCli.cpp` | `okaycli::Main` with `--json` (the okay command line's own code) |
| op.list, op.run, op.<menu item id> | `editor/AutomationOps.cpp` | the menu models, main.cpp's menu functions (`Hooks()`), `editor/MenuActions.cpp`, the toolbar model (`ToolbarModel.hpp`) |
| job, light, nav, material, terrain, animgraph, timeline | `engine/src/Automation/SystemCommands.cpp` | the host's JobTable, SceneLightBake, NavMeshSurface::StartBake / PollBake, Material (.okaymat), Terrain's brushes, AnimStateMachine, Sequence (.okayseq) |
| automation.batch, undo.checkpoint / rollback | `editor/AutomationEditor.cpp` | `Registry::Validate` / `Run`, `EditorHost::BeginEdit` / `EndEdit`, `EditorState::Undo` |
| prefab.open / save / revert / close / state, editor.tools | `editor/AutomationEditor.cpp` | EditorState's prefab mode (OpenPrefab, SavePrefab, RevertPrefab, ClosePrefab), the toolbar model |
| world.*, scene.environment, view.* | `engine/src/Automation/WorldCommands.cpp` | `okay::world` (WorldBuild.hpp), `Scene::RenderSettings`, `Host::EditorView` / `SetEditorView` |
| registry.get | `engine/src/Automation/EngineRegistry.cpp` | the command table, component.types / describe, `OkayApiEntries`, `world::Kinds`, the asset type table |
| script.run | `engine/src/Automation/ScriptRun.cpp` | `CreateScriptVM` (OkayScriptVM, LuaScriptVM, JavaScriptVM), the shared script table |
| script.read / write / edit / check / attach / detach | `engine/src/Automation/ScriptCommands.cpp` | `CreateScriptVM` + `ValidateAll`, `OkayApiUnknownName`, `FindRemovedApiUses`, `OkayApiHooks`, `StarterScriptSource`, `ScriptComponent`, `WriteAssetText` |
| model.build, model.measure, the words model.template.make takes | `editor/AutomationModelBuild.cpp` | `modelcmd::Shape` / `Apply`, `Mesh::ComputeAutoSmoothNormals`, `CheckMesh`, `world::ObjectBounds`, the guided templates |
| model.recipe.*, model.part.*, model.feature.* (and model.build's builder) | `editor/AutomationModelRecipe.cpp` | `okay::modeling::recipe::Expand` (Recipe.hpp), `modelcmd::Shape` / `Apply` / `TemplateMesh`, `Mesh::triPart` (AssignPart, DeleteFaces), `PickFaces` (FaceRule::part), `GameObject::modelRecipe` |
| model.inspect, model.fix (and model.info, check, repair, views, compare) | `editor/AutomationModelInspect.cpp` | `CheckMesh` (highDetail, shapeChecks), `RepairMesh`, `MeasureSurfaceDistance`, `ViewModel` / `CompareSilhouettes`, model.measure / model.apply / model.lod / model.collision through the table |
| model.modifier.* | `editor/AutomationModelModifiers.cpp` | the MeshModifiers component (`Modeling/Modifiers.hpp`: ApplyModifier, EvaluateModifiers, Apply, ApplyAll, Move) |
| play.test | `editor/AutomationEditor.cpp` | play.step's `PlayStepJob` with clicks and a report, `Camera::WorldToScreen`, the log ring |

| api.describe / check, script.project / impact / sandbox / test / make_test / modules / add_module | `engine/src/Automation/ScriptTools.cpp`, `ScriptModules.cpp` | `OkayApiSignature`, `CheckOkayApiCalls`, `IScriptVM::ValidateAll`, `testing::PlayTest`, `scriptdbg::ScriptDebugger`, `VsEditGraph`, OkayBuilder's rules |

`component.call`, `component.get/set` and `script.call` reach every bound class and method (the generated script
bindings, the same table OkayScript, C# and visual scripts use) and every Inspector property, so most of the engine
is reachable without a hand-written command.

## How to add a command

1. Write it next to the system it drives, as a `Command` with a plain summary, its `Param`s (types, defaults,
   options), the result shape in words, the error codes and the flags (`Undoable` for a scene edit).
2. Add it in that file's provider function (`detail::RegisterEngineCommands`, `AddEditorCommands`, ...), or for a new
   system call `okay::automation::AddProvider("system", &AddMyCommands)` from that system's code before the host
   starts. MCP, `okay automation list` and the tests pick it up from the table; nothing else lists commands.
3. Add a check to `tests/test_automation.cpp` that it reaches the real system.

## Mobile app entry points (the C interface's list)

The mobile app (Rust core, branch `claude/rust-app-1`) reaches the editor model and the player through the C interface
(`engine/include/okay/CApi/okay.h`, built on that branch, not here). These are the C++ calls each C function wraps and the
exact C signatures the Rust side calls. Strings returned as `char*` are freed with `okay_string_free`; `int` results are
1 / 0 (or a count, or -1 with `okay_last_error`). One editor and one player run per process.

The editor model is the library `okay_editor_core` (feature map 15.9.1): `EditorState`, `oked::automation::EditorHost`,
`okay::editor::autosave::Model` (`editor/AutosaveModel.hpp`). It starts no programs and shows no file dialogs.

| C function | Calls (C++) |
|---|---|
| `okay_engine* okay_editor_open(const char* project_dir, const char* scene);` | `EditorState::OpenProject` / `Load` (exists on `claude/rust-app-1`) |
| `char* okay_automation_run(okay_engine* e, const char* command, const char* args_json);` | `okay::automation::Commands().Run(EditorHost, ...)` (exists there) |
| `int okay_editor_autosave_start(okay_engine* e, const char* recovery_dir);` | `autosave::Model(autosave::DefaultConfig(recovery_dir))`, `Model::Start(ed)`; returns how many crashed sessions' copies are offered, -1 when the folder or lock could not be made |
| `void okay_editor_autosave_settings(okay_engine* e, int enabled, float interval_sec, int also_save_real_file);` | `autosave::Settings` (kept by the C side, passed to every tick) |
| `int okay_editor_autosave_tick(okay_engine* e, float dt, double now_sec);` | `Model::Tick(dt, now_sec, settings)` then `Model::UnsavedCheck()`; 1 when a copy was written |
| `void okay_editor_autosave_focus_lost(okay_engine* e);` | `Model::FocusLost(settings)` (the app going to the background) |
| `char* okay_editor_recovery_offers(okay_engine* e);` | `Model::Offers()` as JSON: `[{"label","timestamp","readable","error","note","docs":[{"kind","key"}]}]` |
| `int okay_editor_recovery_restore(okay_engine* e);` | `Model::RestoreFront(ed, sinks)` (the app's script and graph sinks), then `DiscardFront()` when it all came back; 0 with `okay_last_error` = `RestoreOutcome::Describe()` |
| `int okay_editor_recovery_discard(okay_engine* e);` / `void okay_editor_recovery_keep(okay_engine* e);` | `Model::DiscardFront()` (returns the files left) / `Model::KeepFront()` |
| `void okay_editor_autosave_end(okay_engine* e, int clean);` | `Model::End(clean)` |

The player is the library `okay_player_run` (`player/PlayerRun.hpp`, feature map 42.6.10 and 42.6.11):

```c
typedef struct okay_player_options {
    const char* game_dir;      /* an exported game's data folder or a project folder; NULL = beside the program */
    const char* scene;         /* NULL = the game's start scene (a project: its main scene) */
    int headless;              /* 1 = no window, renderer or sound */
    int frames;                /* 0 = until the game quits */
    float frame_seconds;       /* a headless frame's step; 0 = 1/60 */
    int console;               /* 1 = allow the ` console */
    const char* const* args;   /* more player flags (--save-dir DIR, --cvar NAME=VALUE ...) */
    int arg_count;
} okay_player_options;
/* stats_json: {"frame":N,"dt":S,"overlay":["..."],"systems":[{"name","avg_ms","peak_ms"}]}; return 0 to stop the run */
typedef int (*okay_player_frame_fn)(const char* stats_json, void* user);
int okay_player_run(const okay_player_options* options, okay_player_frame_fn frame, void* user);   /* the exit code */
int okay_player_overlay(int page);          /* 0 off, 1 frame, 2 systems, -1 next (as F3); returns the page now */
int okay_player_toggle_console(void);       /* 1 when open now; ignored where the console is not allowed */
void okay_player_show_errors(int open);     /* the on-screen error list */
char* okay_player_errors(int max);          /* [{"kind":"Script|Load|Missing file|Other","warning","message","file","line","column","repeat"}] */
void okay_player_clear_errors(void);
char* okay_player_last_stats(void);         /* the last frame's stats_json */
```

| C function | Calls (C++) |
|---|---|
| `okay_player_run` | `okay::player::Run(RunOptions)` (`onFrame` turns `FrameStats` into the JSON) |
| `okay_player_overlay` | `SetOverlay` / `CycleOverlay` / `CurrentOverlay` |
| `okay_player_toggle_console` | `ToggleConsole` |
| `okay_player_show_errors` | `SetErrorListOpen` |
| `okay_player_errors`, `okay_player_clear_errors` | `Errors(max)`, `KindName`, `ClearErrors` |
| `okay_player_last_stats` | `LastStats` |

Not in the editor model, so not reachable from the app: the AI agent's Claude Code backend (`AutomationClaudeCode.cpp`,
starts a program), Build Game, Git, the Android build and file dialogs.

## Not covered yet

See the feature map entry (41.15) "Open" line: it is the one list.
