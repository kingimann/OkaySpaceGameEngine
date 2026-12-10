# OkayBuilder: audit of the existing visual scripting system (2026-12-09)

Internal record. Owner request 2026-12-09: a system called OkayBuilder that makes visual scripts from guided choices, with no AI,
fully offline, reusing our visual scripting system. This note says what exists today, what OkayBuilder reuses as it is, what has to
be improved first, and what overlaps. The design is in [okaybuilder.md](okaybuilder.md). Feature map: 14.10.

**How this was made.** By reading the code on branch `claude/okaybuilder`. Nothing was built and nothing was run. Every line
number is from that branch. Where a claim comes from reading only and could be wrong in practice, it says "unverified".

## 1. What exists today

### 1.1 Two graph models

There are two models of a graph, and OkayBuilder must write into the right one.

- **The running graph.** `okay::vs::NodeGraph` (`engine/include/okay/VisualScript/NodeGraph.hpp:153-451`). It is built from
  `.okayvs` text. It throws away positions and comment frames. It cannot be saved.
- **The editable graph.** `okay::editor::vsed::VsEditGraph` (`editor/VisualScriptModel.hpp:1131-1620`). It holds blocks with
  positions, wires, comment frames, variables, save, load and undo. The Visual Script window edits exactly this object. It has no
  drawing code (`:2-7`), but it lives in the editor folder and includes editor headers (`:9-49`).

A block in the editable graph is `VsEditNode {id, type, arg, x, y, pinDefault}` (`:1022-1026`). It has one text field and one typed
value per input. It has no size, no owner and no group. Wires are `VsExecLink {from, pin, to}` (flow) and
`VsDataLink {consumer, inPin, producer, outPin}` (value) (`:1066-1067`). Pins are numbers, not names. One flow exit may have many
wires, run in file order (`:1247-1250`; the loader puts a hidden Sequence behind it, `engine/src/VisualScript/NodeGraph.cpp:1204-1214`).
One value input holds one wire (`:1258-1262`).

### 1.2 The file format

`.okayvs` is plain text, one line per thing. `VsEditGraph::toText` writes it (`editor/VisualScriptModel.hpp:1423-1447`): a header
comment, `nodelib`, `struct`, `decl` or `var`, then per block `node`, `default`, `pos`, `entry`, then `exec`, `data`, `comment`,
`knot`. The game reads it in `NodeGraph::Parse` (`engine/src/VisualScript/NodeGraph.cpp:995-1244`). The editor reads it in
`fromText` / `textLine` (`editor/VisualScriptModel.hpp:1476-1619`).

Facts that shape the design:

- The file has **no version line**.
- A line that starts with `#` is a comment for every reader. The game's tokenizer drops it (`NodeGraph.cpp:1038-1039`). The
  content check that players and Live Updates use skips it (`shared/GameContentValidators.hpp:42`). The editor drops it on load
  and writes only its own header comment on save (`VisualScriptModel.hpp:1425`).
- A line with an **unknown first word** is treated three different ways. The game skips it with a warning (`NodeGraph.cpp:1139-1143`).
  The editor silently drops it (`VisualScriptModel.hpp:1521-1584`, no else branch). The content check **refuses the whole file**
  (`shared/GameContentValidators.hpp:32, 45-46`). Released players therefore refuse a graph with any new line kind.
- The content check's list has no `nodelib` (`:32`), so a graph that uses custom nodes is refused by it today. Confirmed
  2026-12-09 and left refused on purpose, with a test: allowing it lets a downloaded graph make the loader read a Lua or C# node
  script that the content check never sees. It is a security decision, not a format fix (design note, 11.1).
- Block ids are kept across save and load. A new id is `nextId++` (`:1186`). After a load `nextId` is the highest id plus one
  (`:1618`), so an id can be used again after the highest block is deleted.

### 1.3 The node registry

Each block type is described in two tables that must agree by hand.

- **Engine side: pin types.** `kRows` in `engine/src/VisualScript/VsTypes.cpp:23-653` plus two generated row files. About 1,111 rows
  (counted with grep). `NodeSignature {execIn, ins, outs}` (`engine/include/okay/VisualScript/VsTypes.hpp:17-20`) has one letter per
  value pin. It has **no count of flow exits**.
- **Editor side: titles, pin labels, flow exits, categories.** `VsDef` (`editor/VisualScriptModel.hpp:112-128`), built from `:288`
  on. Lookup `FindDef` (`:1006`). Per-graph pins for functions and switches: `VsDefFor` (`:1737`).
- When the two disagree, the only signal is a line on stderr (`:133-148`).
- Custom blocks register at run time: `RegisterNodeType` (`engine/include/okay/VisualScript/VsNodeRegistry.hpp:62`), script blocks
  through `nodelib` lines (`engine/include/okay/VisualScript/VsCustomNodes.hpp:28-29, 67, 76`).

Pin types and what fits what: `PinType` (`engine/include/okay/VisualScript/VsPinType.hpp:6-16`), `PinCompatible`
(`engine/src/VisualScript/VsTypes.cpp:761-770`), `ConversionHint` (`:787-803`), editor wrapper `VsWireOk`
(`editor/VisualScriptModel.hpp:3093-3098`).

### 1.4 How a graph runs ("compile")

There is no compile step. `NodeGraph::Parse` turns the text into node objects and the game walks them
(`engine/src/VisualScript/NodeGraph.cpp:262-337`). Values are pulled on demand each time, with no caching (`:66-113`).
`CompileToOkayScript` (`editor/VisualScriptModel.hpp:2608`) only makes a text view for the OkayScript panel and for export. A graph
that OkayBuilder writes therefore runs on the same path as one made by hand.

- **Events** are found by `entry` lines, not by block type (`NodeGraph.hpp:228-253`). The editor writes the entry line through
  `VsEntryName` (`VisualScriptModel.hpp:1085-1126, 1437-1438`). Several entries for one event all run, in the order they were added.
- **Attach and run:** `VisualScriptComponent::LoadFromText` (`engine/include/okay/Components/VisualScriptComponent.hpp:25-29`), then
  the scene's Start and Update.
- **Functions:** `FunctionStart`, `CallFunction`, `Return` with a text signature (`VsTypes.hpp:48-60`). There are no sub-graphs.
- **Limits:** 64 pins, 2,000 variables, 1,000,000 steps per event (`NodeGraph.hpp:291-323`).
- **Errors while running:** `SetRuntimeErrorHook` (`NodeGraph.hpp:453-465`) gives the block's file id.
- **Tracing:** `NodeGraph::Tracing()` counts how often each block ran (`NodeGraph.hpp:98-101, 290`).
- **Live reload** keeps running state by block id and type (`engine/src/Components/VisualScriptComponent.cpp:78-87`). Breakpoints
  are kept by file and block id (`engine/include/okay/VisualScript/VsDebug.hpp:30`).

### 1.5 The checker

`ValidateGraphText(text, baseDir)` (`VsTypes.hpp:66-77`, code `VsTypes.cpp:892-1269`) returns problems with a severity, a block id
and a message. It finds wires whose types do not fit (`:1071-1082`), blocks nothing reaches and events with nothing wired
(`:1100-1106`), variables read but never set (`:1191`), unknown keys (`:1202`), six blocks' required inputs (`:1232-1247`) and
missing prefab files (`:1249-1260`).

It does **not** check: a pin number the block does not have (the type lookup answers Any, `:718-729`; unverified, from reading),
flow-exit numbers at all, typed values against the pin's type, required inputs in general, or loops. Problems have no stable code,
only text.

### 1.6 The editor

One app, two hosts: `vsapp::VisualScriptApp` (`shared/VisualScriptApp.hpp:62-290`) is the editor's Visual Script window and the
separate program. Useful pieces that exist:

- Add and wire: `g.add`, `linkExec`, `linkData`, `declare`, `setVarDefault` (`editor/VisualScriptModel.hpp:1185-1319`). None of
  them checks anything.
- Merge a piece of graph in with fresh ids: `VsPasteText` (`:3602-3636`). It merges variables **by name only** and the existing
  one wins silently (`:3621-3625`).
- Layout: `VsAutoArrange` columns (`editor/VsCanvasTools.hpp:87-134`), size estimate `VsEstBox` (`editor/VisualScriptEasyOps.hpp:32`),
  `VsPlaceBeside` (`:58`), `VsFreeCorner` (`:81`), `VsSnap` (`VsCanvasTools.hpp:16`).
- Comment frames: `VsComment {x, y, w, h, text, color}` (`VisualScriptModel.hpp:1069-1070`). A frame has no id and no member list.
  Dragging a frame moves the blocks whose top-left corner is inside it (`shared/VisualScriptAppCanvas.cpp:597-599`).
- Undo and redo: whole-graph text snapshots, 200 steps (`VisualScriptModel.hpp:3037-3072`). There is no "begin / commit" pair.
- Compare two graphs: `VsDiffGraphs` (`editor/VsGraphDiff.hpp:37`).
- Save and Play: `PublishOpenGraph` (`VisualScriptModel.hpp:3306`), `VsAttachToObject` (`editor/VsEditorActions.hpp:131`). The app
  has Stop Play (`shared/VisualScriptApp.hpp:83`) but no Play button of its own.
- Headless commands: `vs.create`, `vs.add_node`, `vs.connect`, `vs.recipes`, `vs.add_recipe` and more
  (`editor/AutomationVs.cpp:213-479`). The phone editor has no graph reader of its own: it draws what `vs.inspect` returns and edits
  through these commands (`rust/src/launcher_app/editor/logic.rs:2-6, 806, 884, 993`; read for this note).
- There is no read-only graph view. `drawCanvas` (`shared/VisualScriptAppCanvas.cpp:74-806`) mixes drawing and input and always
  draws the active tab.

### 1.7 Tests

- Headless play: `okay::testing::PlayTest` (`engine/include/okay/Testing/PlayTest.hpp`), fixed 1/60 s step, seeded random, captured
  log. Only one may be alive at a time (`:18-19`).
- Scene fingerprint: `DigestScene` (`engine/include/okay/Testing/Regression.hpp:100-121`). It covers objects, transforms and
  component types. It does not cover variables, time scale or save data.
- The closest thing to a mass test: `tests/test_vs_registry_effect.cpp` builds a small graph around every block type and proves each
  by a difference (`RunScenario`, `:553-577`). It resets process-wide state by hand (`:124-130, 554-559`) and keeps a "known gaps"
  list that may only shrink (`tests/vs_registry_known_gaps.inc`).
- Recipes and templates are run and checked for real effects (`tests/test_vs_recipes.cpp:104-239`, `tests/test_vs_templates.cpp`).
- Tests can use the editable model without the editor program (`tests/CMakeLists.txt:2321-2325`).
- Limits: each test gets 300 seconds (`scripts/precheck.sh:256`, `.github/workflows/ci.yml:126`). Compiling is the main cost, so the
  mass test must be one program. No shrinker and no combination generator exist anywhere in the repository.

## 2. What OkayBuilder reuses as it is

| Job | Existing code |
|---|---|
| The output | `VsEditGraph` and its `.okayvs` text; the same object the Visual Script window edits |
| Loading and running | `NodeGraph::Parse`, `VisualScriptComponent`, every existing block |
| Checking | `ValidateGraphText`, `VsWireOk`, `PinCompatible`, `ConversionHint` |
| Events | event blocks plus `VsEntryName`; custom events with `OnEvent` and `SendEvent` |
| Functions | `FunctionStart` / `CallFunction` / `Return`, `ParseFunctionSignature`, `VsUniqueFunctionName` (`editor/VsCollapse.hpp:34`) |
| Text reading | `TokenizeLine`, `QuoteText`, `ParseQuoted` (`NodeGraph.hpp:18-31`) |
| Question kinds | `QbKind` and `QbField` (`engine/include/okay/VisualScript/QuickBlocks.hpp:27-34`) and their widgets (`shared/VisualScriptAppFields.cpp`) |
| Choice lists | `VsGatherChoices` (`editor/VisualScriptModel.hpp:3824-3890`) |
| Headings | `kVsIntents` (`editor/VisualScriptGuide.hpp:401-447`) |
| Preview of changes | `VsDiffGraphs` |
| Undo and redo | `VsUndo` / `VsRedo` |
| Debugger, live values | `VsDebugger`, tracing, live reload by block id |
| Headless driving | the `vs.*` commands; the phone gets new ones for free |
| Test base | `PlayTest`, `DigestScene`, `okaytest::Sandbox`, the proof-by-difference method, the shrinking "known gaps" list |
| Custom blocks in packs | `RegisterNodeType`, `nodelib` |

## 3. What must be improved first

Each item is a change to the existing system, not new code beside it (rules 19c, 19d).

1. **Move the editable model to the engine.** `VsEditGraph`, `VsEditNode`, the links, `VsComment`, `VsDef` and its lookup,
   `VsWireOk`, `VsPasteText`, `VsAutoArrange`, `VsEstBox` leave `editor/VisualScriptModel.hpp`, `editor/VsCanvasTools.hpp` and
   `editor/VisualScriptEasyOps.hpp` for `engine/include/okay/VisualScript/`. Aliases stay in `okay::editor::vsed`, so about 30 files
   and 60 tests compile unchanged. A move, not a copy.
2. **One description per block.** Flow-exit count and labels, pin labels and a "required" flag join the engine table
   (`VsTypes.hpp:17-20`). The stderr warning (`VisualScriptModel.hpp:133-148`) becomes a failing test. A lookup by pin name is added.
3. **Checked calls.** `add`, `linkExec`, `linkData` (`:1185-1262`) get checked versions that return an error.
4. **Checker gaps** in `engine/src/VisualScript/VsTypes.cpp`: a pin the block does not have, flow-exit numbers, typed values that
   do not fit, required inputs for every block, loops, and a stable code on each problem (`VsTypes.hpp:66-72`).
5. **Merge instead of paste.** `VsPasteText` (`:3602-3636`) reports a variable clash instead of hiding it, returns the id map and
   copies frames.
6. **Ids never reused.** A stored high-water mark replaces "highest plus one" (`:1618`).
7. **Hand-kept lists get tests:** the default-field table in `add` (`:1187-1203`), the event list in `VsEntryName` (`:1085-1126`),
   the block lists in `renameVar` (`:1349-1352`).
8. **Undo as one named step.** A begin / commit pair next to `VsTrackUndo` (`:3057-3072`).
9. **Pure layout helpers.** "Arrange these blocks" lifted out of the `vs.autoArrange` command (`editor/VsIdeModel.hpp:136-147`);
   "frame these blocks" lifted out of `VsCommentAround` (`:291-308`, fixed 230x140 sizes today).
10. **A read-only graph drawing function** split out of `drawCanvas` (`shared/VisualScriptAppCanvas.cpp:74-806`); the minimap
    (`:684-707`) uses it too.
11. **A Play hook** beside `Config::stopPlay` (`shared/VisualScriptApp.hpp:83`).
12. **A typed part table** replacing the word matching in `VsAddTemplateComponents` (`editor/VisualScriptTemplates.hpp:782-802`),
    where "Trigger" and "Solid" both add a box collider and the first one wins (`:787-795`).
13. **Test helpers shared.** The copied Attach / Tick / Keys helpers (`tests/test_vs_runtime.cpp:22-41`,
    `tests/test_vs_templates.cpp:29-41`, `tests/test_vs_recipes.cpp:32-41`) and the state reset
    (`tests/test_vs_registry_effect.cpp:124-130, 554-559`) become one header and one engine-side reset function.
14. **Block names under rule 19g.** `docs/scripting/okay_api.md:19-20` lists visual-script block names that copy another engine as
    not done. The first rules would bake such names into saved graphs. They are settled before the first rules (design note,
    owner decisions).

## 4. What overlaps, and the decision for each

| Existing thing | Where | Decision |
|---|---|---|
| Recipes, 16 one-click graphs | `VsRecipes()`, `editor/VisualScriptRecipes.hpp:41-110` | Become OkayBuilder rules with default answers. The table and `recipe::Rule` / `Note` (`:27-36`) are deleted in the change that replaces them. |
| More recipes, 5 graphs | `VsExtraRecipes()`, `editor/VsEditorActions.hpp:57-78` | Same. "Collect coins and score" exists in both lists today with different graphs; it becomes one rule. |
| Templates, 30 whole graphs | `VsTemplates()`, `editor/VisualScriptTemplates.hpp:713-771`, builder `tpl::G` `:40-58` | Become rules and saved setups. `VsApplyTemplate` (`editor/VsEditorActions.hpp:107-129`), which replaces the whole tab, becomes "new graph from a saved setup". |
| Start cards | `VsStartCards`, `editor/VisualScriptStart.hpp:27` | Stay as the way in. They list rules from the one registry. |
| Quick blocks, about 70 | `engine/include/okay/VisualScript/QuickBlocks.hpp:113-420`, expander `Emit` `:560` | Stay for hand use. Their body language IS the rule body language. A Quick block that a rule covers keeps no body of its own: it points at the rule. One body per behaviour. |
| The Rule block's lists | `QbRuleEvents` / `QbRuleConditions` / `QbRuleActions`, `QuickBlocks.hpp:53-104` | Seed for the later general-logic rules. Not copied. |
| Action Lists runtime | `engine/include/okay/Components/ActionList.hpp` | Not touched. OkayBuilder never emits Action steps. Where a job exists only as an Action step, the block is added to Visual Scripting first. |
| Action step catalogue | `editor/ActionsTable.hpp:24-352` | Read for plain wording only. The Steam and PlayFab groups (`:266-284`) get no rules (rule 19a). |
| Dead rule cards | `DrawSimpleRules`, `editor/main.cpp:10475`, no caller | Deleted in the duplicates batch (safe default; the owner may say reconnect). |
| Dead import | `VsCodeToHandlers` / `VsCodeLineToItem`, `editor/ActionsTable.cpp:449-580`, no caller | Deleted in the same batch. |
| Custom Actions library | `editor/main.cpp:1577-1579, 2197-2224` | Left alone. Saved setups are not a second copy of it: it stores Action steps, setups store answers. |
| Guided modeling | `engine/include/okay/Modeling/Guided.hpp`, `editor/GuidedPanel.*` | Stays for models. OkayBuilder copies no code from it. It follows the same idea (generate, analyze, regenerate with Keep / Discard, `Guided.hpp:187-218`). The page is a page of the Visual Script app, not a copy of GuidedPanel. |
| Ready-made components | `engine/include/okay/Components/NoCode.hpp` (`Collectible` `:45` and others) | Not used by the first rules. Their score lives in Action List variables (`NoCode.hpp:21-22`) while graph blocks use scene variables; whether the two are bridged is unverified. Stage 0 writes a failing test for it. |
| Example graphs | `examples/visual_script/*.okayvs`, 72 files in the repository | Stay. They are the corpus every new checker rule and every format change must leave loading and saving the same. |
| OkayScript view | `CompileToOkayScript`, `editor/VisualScriptModel.hpp:2608` | Stays a view. OkayBuilder never goes through text code. |
| Stale feature-map rows | `docs/feature_map/14-visual-scripting.md`, parts 14.6.4, 14.6.7, 14.8.3, 14.8.4 | Corrected in the same change as this note. |

Names already taken, which OkayBuilder does not reuse for its own things: "Recipe" (graphs, modeling, crafting), "Template",
"Guided" (modeling). "Builder" sits near Build mode, Block Builder, Structure Builder and the Build window; the system keeps the
owner's name and the on-screen label is a separate choice (design note, owner decisions).

## 5. Still unverified

- ~~That the checker passes a pin number the block does not have.~~ Confirmed by a failing test on 2026-12-09 (value inputs, value
  outputs and flow exits: zero problems reported for each); fixed with three coded warnings. See the design note, 11.1.
- ~~The cost of one generate, check and play run.~~ Measured: about 0.3 ms for 9 blocks and 0.7 ms for 72 blocks over 60 frames (11.1).
- Whether Action List score and scene-variable score are bridged.
- Open claims on these files on issue #422.
- `AddNodeRequirement`, named in the feature map (14.2), was not found by grep.
- ~~Most pin labels beyond the worked example in the design note.~~ Every hand-described block's pin labels and flow exits are in
  the engine's one block table since Stage 2 (`BlockTable`, `PinIndex`; design note, 11.3).

## Possible IP conflicts

None found in the code that was read. The file headers say the code was written for this project
(`editor/VisualScriptModel.hpp:8`, `QuickBlocks.hpp:7`). Two things to settle, both in the design note: block names that
`docs/scripting/okay_api.md:19-20` lists as copying another engine's script API (rule 19g), and the wording "Game-Creator-style" in
`engine/include/okay/Components/ActionList.hpp:16` and `docs/scripting/visual_scripting.md:125`, which OkayBuilder does not carry over.
