# OkayBuilder: design note (2026-12-09)

Internal record. Owner request 2026-12-09: "a system called OkayBuilder that automatically generates visual scripts through guided
user selections. This is NOT an AI system. It must be entirely deterministic, rule-based, offline and require no external services."
The audit of what exists is in [okaybuilder_audit.md](okaybuilder_audit.md). Feature map: 14.10.

**State.** This is a design. Stage 0 (measure) and Stage 1 (names and marks) were built and run on Linux on 2026-12-09; sections
11.1 and 11.2 say exactly what, with the numbers. Stage 2 (11.3) and Stage 3 (11.4) were built and run on Linux the same day: the
first three rules generate scripts through `vs.build` and the tests. Stage 4 (11.5), the architecture gate, was built and run on Linux
on 2026-12-10: a section is rebuilt with new answers and the person's changes survive, with every property of 6.5 and every row of 6.4
under test; Stage 6 (11.6), the page "Build it for me" with the overlap of the recipes and templates removed, was built and run on Linux on
2026-12-10, before Stage 5 (mass testing), which is not done. Other claims about existing code come from reading it; line
numbers are from branch `claude/okaybuilder` before that work. The design was reviewed three times for flaws; section 14 lists
each flaw and where it is answered.

## 1. Name, home, entry (rule 19e)

- **Official name:** OkayBuilder. It is a part of Visual Scripting (area 14), not a system beside it.
- **Home:** `engine/include/okay/VisualScript/Builder/` and `engine/src/VisualScript/Builder/`. The built-in rule files live inside
  the home, in `engine/src/VisualScript/Builder/rules/okay.core/`.
- **Entry file:** `engine/include/okay/VisualScript/Builder/OkayBuilder.hpp`. Namespace `okay::vs::builder`.
- **Doc:** this note.
- **Other places, all listed under the one registry entry:** the page `shared/VisualScriptAppBuilder.cpp` (a page of the existing
  Visual Script app, not a new window); the test `tests/test_vs_builder.cpp` with its data in `tests/builder/`; in a game project,
  `Assets/Builder/` (saved setups and packs).
- **Words used inside:** rule, pack, setup, section, answer, scenario. "Recipe", "Template" and "Guided" are not reused; each
  already means something else here.
- **One file family.** Rules, packs, setups, the ban list and the name list are all `.okayrule` text with one reader. The first
  line says the kind: `okaybuilder 1 rule`, `pack`, `setup`, `bans` or `names`.

## 2. The idea in short

OkayBuilder's only output is ordinary edits to the existing editable graph (`VsEditGraph`), saved as ordinary `.okayvs`, loaded by
`NodeGraph::Parse` and run by `VisualScriptComponent`. No OkayScript text is made on the way. `CompileToOkayScript` stays a view.

Five pieces, all deterministic and offline:

1. **Rule.** One data file: questions, what the rule provides and needs, a graph body, and scenarios that prove it. No C++ per rule.
2. **Setup.** Plain text listing the chosen rules and answers. It is the saved configuration, the test case and the shrinker's input.
3. **Resolver.** A pure function: setup plus registry gives a plan, or a list of problems in plain sentences.
4. **Writer.** Checked calls on `VsEditGraph` that create blocks, wires, variables, events, functions and frames. Each chosen rule
   becomes one **section** with ownership marks.
5. **Harness.** Runs every rule's scenarios alone and in combination, shrinks failures, records them and feeds the ban list that the
   page also reads.

**What it grows out of (rules 19c, 19d).** The three lists of ready-made graphs (`VsRecipes()`, `VsExtraRecipes()`, `VsTemplates()`)
and the two private text builders (`tpl::G`, `recipe::Rule`) become rules and setups and are deleted in the changes that replace
them. The rule body is the Quick-block body language, kept as it is and extended.

**Banned from rules**, refused by the rule loader and by the gate: `RunSnippet`, `CallMethod`, `GetProperty`, `SetProperty`,
`SendMessage`, `Broadcast`, the untyped `Fn.<builtin>` blocks and Quick-block (`Qb*`) blocks. Rules never emit Action List steps.
No Steam or PlayFab rules (rule 19a). Graph functions (`FunctionStart` / `CallFunction`) are allowed and used.

## 3. The rule format

Data only. A rule is read with the tokenizer graphs already use (`TokenizeLine`, `ParseQuoted`, `NodeGraph.hpp:18-31`). C++ holds
only the struct the file parses into and `RegisterRuleText(text, owner)`. A rule that cannot be said in the file means a block or a
line kind is missing, and that is what gets fixed.

**Delivery.** Built-in rule files are turned into a string table at build time and compiled into the engine. Nothing depends on an
asset folder being shipped (`assets/` holds only fonts, shaders, textures and ui today). A test checks the rule list is not empty in
the packaged layout.

### 3.1 Parts of a rule file

- **Header:** `okaybuilder 1 rule`, `id`, `version`, `title`, `says` (one plain sentence), `topic` (an existing heading from
  `kVsIntents`), optional `order <n>`.
- **Questions:** `ask <name> <Kind> <default> "<question>" [choices "label~value|..."] [min n] [max n] [when <condition>]
  [default from <capability>.<name>]`. Kinds are the existing `QbKind` set (Text, Number, Key, Object, Choice, Colour, Preset, Name)
  plus Bool, Tag, File, Variable and List. Every question has a default, so Next, Next, Apply always gives a working script.
- **Conditions** (`when`, and `IF` in the body) can read: this rule's answers (`who==tag`, `speed > 0`), whether a capability is
  present (`has score.total`), another section's answer through a capability (`score.total.start > 0`), whether the object has a
  part (`object has Rigidbody`), joined with `and` / `or`. A question another card already answered can take its default from there
  (`default from tag.player`) or be hidden.
- **Dependencies:** `provides <capability>`; `requires <capability> [auto <rule id>]`; `after <capability>` / `before <capability>`
  (order only). Capability names come from one checked list (`names.okayrule`: name, plain label, meaning). Packs add names under
  their own prefix.
- **Shared things:** `slot <capability> = var <scope> <Type> <name> default <v>` is a shared variable a provider rule owns; other
  rules write `{slot:<capability>}`. `slot <capability> = function <signature>` is a shared function; others call it. `slot
  <capability> = event <name>` is a shared custom event.
- **Private variables:** `var <local> <Type> <scope> <default> "<plain name>"`. The variable is named from the rule's own words
  ("patrol_speed"), with a number only on a clash ("patrol_speed_2"). Never "s3_speed".
- **Parts:** `part <Trigger|Solid|Rigidbody|Text|Bar|Audio|Particles|Health|...> [when ...]` for this object;
  `needs other <part>` for the object that touches it (shown as a plain hint).
- **Conflicts:** `claims <resource>` is exclusive and evaluated after answers are filled in (`claims key:{jumpKey}`,
  `claims moves:position`). `conflicts <rule id or capability> "<plain reason>"`.
- **Body:** `graph ... end`. See 3.2.
- **Proof:** `scenario <name> ... end`. See 3.4.

### 3.2 One body language

There is one grammar, the Quick-block one (`QuickBlocks.hpp:8-12`), with the same word order. It is extended, not replaced:

| Line | Meaning | Status |
|---|---|---|
| `N a Type args` | a block with local name `a` | as today; local names may be words |
| `D a pin value` | a typed value on an input | as today; `pin` may be a number or the pin's label |
| `X a pin b` | a flow wire from exit `pin` of `a` to `b` | as today; label allowed |
| `W c inPin p outPin` | a value wire into `c` from `p` (reader first) | as today; labels allowed |
| `E entry a` | `a` is an event entry | as today; the writer checks it equals `VsEntryName` |
| `IN a`, `OUT a pin` | where flow enters and leaves when used as one Quick block | as today |
| `NOTE "text {answers}"` | the section's frame text | new |
| `IF <condition>` / `ELSE` / `END` | one level, no nesting | new |
| `FN <signature>` ... `ENDFN` | blocks that form a graph function | new, Stage 3 |
| `REPEAT <list answer> AS <name>` ... `ENDREPEAT` | the lines once per list item, local names numbered | new, Stage 3 |

Placeholders: `{0}`, `{v0}`, `{q0}` and the key forms (`{kr1:0}`) work as today. New: `{name}`, `{v:name}`, `{q:name}` by answer
name, and `{slot:<capability>}`. Labels are turned into numbers once, when the rule loads. An unknown label fails the load with the
file and line. Today's bodies load unchanged, because numbers stay legal.

**One body per behaviour.** A Quick block that a rule covers loses its own `body` text and gets a `rule` id instead. `Emit`
(`QuickBlocks.hpp:560`) expands the rule's body with the block's fields as answers. So "Move With Keys" as one Quick block and as a
generated section are the same lines, and they cannot drift. The shared parser and this switch land in Stage 3, with
`tests/test_vs_quick_blocks.cpp` green and the run-time expansion unchanged. `QbCollectOnTouch`, `QbMoveWithKeys`, `QbPatrol` and
`QbJumpOnKey` are converted with the first rules.

### 3.3 One fully worked rule

`engine/src/VisualScript/Builder/rules/okay.core/pickup.score.okayrule`. Block types and the pin labels Amount and On were checked
against the editor table (`editor/VisualScriptModel.hpp:330, 390, 430, 499, 965`). Entry names follow `VsEntryName` (`:1091, 1117`).
`PlaySound` has no value pins, so it plays the object's own sound. Order (add, sound, hide) matches today's `QbCollectOnTouch`
(`QuickBlocks.hpp:185`). Not run. Block names are today's; see the owner decision on names in section 13.

```
okaybuilder 1 rule
id okay.core/pickup.score
version 1
title "Collect on touch"
says "When something touches this object, add points and hide it."
topic "Score and health"
ask points Number 1 "How many points?" min 0 max 1000
ask who Choice anything "Who can collect it?" choices "Anything~anything|Only things with a tag~tag"
ask tag Tag Player "Which tag?" when who==tag default from tag.player
ask sound Bool yes "Play this object's sound?"
requires score.total auto okay.core/score.keep
part Trigger
part Audio when sound==yes
needs other Rigidbody
graph
IF who==tag
N touch OnTagEnter {tag}
E OnTagEnter:{tag} touch
ELSE
N touch OnTrigger
E OnTrigger touch
END
N add AddSceneVar {slot:score.total}
D add Amount {v:points}
N hide SetActive self
D hide On 0
X touch 0 add
IF sound==yes
N play PlaySound
X add 0 play
X play 0 hide
ELSE
X add 0 hide
END
IN touch
NOTE "Collect: gives {points} point(s), then hides"
end
scenario collects_once
uses event:touch
disturbs hides:self
scene other Toucher tag answer:tag with Rigidbody
touch Toucher self
until inactive self within 30 frames
expect var {slot:score.total} changed by answer:points
expect once add
holds always
end
```

The provider it pulls in:

```
okaybuilder 1 rule
id okay.core/score.keep
version 1
title "Keep a score"
says "Remembers a score for the whole scene."
topic "Score and health"
ask start Number 0 "What does the score start at?"
provides score.total
slot score.total = var scene Number score default {v:start}
scenario starts_at
frames 2
expect var {slot:score.total} == answer:start
holds alone
end
```

**Checked on paper against "Keep a score" with start 5.** The touch adds 1. The score is 6. The pickup's check is "changed by 1",
measured as a difference (section 9.2), so it holds. The provider's check "== 5" is marked `holds alone`, so it is not asked in
combination. With two pickup sections on one object (tags A and B), each section's check is the difference its own section makes,
so both hold.

Later authoring aid, not a second format: "Make a rule from this script" writes this same file from a hand-made graph.

### 3.4 Scenarios

A scenario is how a rule proves itself. Lines:

- **Subject.** `self` is the one object the graph sits on. Every rule shares it. Other objects are declared with `scene other
  <Name> ...` and are private to the rule (`pickup.Toucher`), so two rules never fight over a name.
- **Inputs.** `hold answer:<keyAnswer> <frames>`, `tap ...`, `touch <A> <B>`, `raise <event>`, `send <Event>`, `frames <n>`,
  `until <expectation> within <n> frames`. Inputs that depend on an answer are written by the harness from the setup
  (`answer:rightKey`), never through the same placeholder code the body uses. A wrong placeholder therefore shows.
- **Real touch by default.** `touch A B` places B inside A with the parts from the `part` and `needs other` lines, turns physics on
  for that scenario, and steps. `raise touch` calls the engine callback directly. A rule whose every scenario uses only `raise` is
  marked "delivery not proven" on its card and counted in a list that may only shrink.
- **Checks.** Relative: `expect var <slot or name> changed by <v>`, `increased`, `decreased`; `expect moved self +x`; order checks
  with tolerance (`rose above start`, `later back within 0.05`). Absolute: `expect var ... == v`, `expect active|inactive <obj>`,
  `expect text`, `expect timescale`. Counting: `expect once <local>`, `expect ran <locals>`, through the block run counter
  (`NodeGraph.hpp:98`), not through frame timing.
- **What it touches.** `uses <thing>` (`event:touch`, `time`, `key:<answer>`) and `disturbs <thing>` (`hides:self`, `time`,
  `scene`). The harness uses these to decide what can be proven together (section 9.2).
- **Scope.** `holds always` (must hold in every combination, and must be relative or counting) or `holds alone`.
- Scenario lines may use answers and one-level `IF`.

Every rule needs at least one `holds always` scenario, and one scenario per question that shows the answer matters (section 9.3).

## 4. Building the graph

Everything goes through the existing editable model, after it has moved (not been copied) to the engine. The builder never writes
`.okayvs` text by hand and has no block list of its own.

**Checked calls** live in the moved model, beside today's unchecked `add` / `linkExec` / `linkData`
(`editor/VisualScriptModel.hpp:1185, 1247, 1258`), so the canvas and the `vs.*` commands can use them too:

- `AddChecked(type)`: the type exists, is not switched off (`VsNodeSuppressed`, `VsNodeRegistry.hpp:74`) and is not banned.
- `PinIndex(type, direction, label)`: one lookup over the block table, custom-block info and `VsDefFor` for functions.
- `SetFieldChecked` / `SetPinChecked`: the value parses as the pin's type.
- `LinkExecChecked`: the flow exit exists. `LinkDataChecked`: `VsWireOk` accepts it.

If types do not fit, the **rule load** fails with the `ConversionHint`. The writer never inserts a converter and never renames
anything by itself. What a rule makes is exactly what its file says. Each error carries the rule id and file line.

**One merge function.** `VsPasteText` (`:3602-3636`) is generalised into `VsMergeFragment`. It returns the old-to-new id map,
accepts kept ids, copies frames, and reports a variable whose name matches but whose type or scope differs. `VsPasteText` becomes
its caller. The writer builds each section in a scratch graph and merges it in.

**Variables.** A slot is declared once per graph. A user variable with the same name, type and scope is adopted, marked `adopted`,
and the page says so; an adopted variable is never deleted and its default is never overwritten. A different type is a problem
shown on the page.

**Events.** An event is a block; `toText` writes its `entry` line. By default each section owns its own event blocks, so every
section can be removed alone. Run order between sections is not left to chance:

- On every write (not only the first), the owned event blocks are placed in the block list in resolver order, then rule-file
  order. Hand-made blocks keep their order among themselves and their place relative to the first owned block.
- Several owned wires on one flow exit are ordered by rule-file order, and placed before hand-made wires on that exit.
- The gate checks that the entry order equals the resolver order.
- Rules that declare `after` / `before` carry a scenario that fails when the order is reversed.

**Functions.** A rule's `FN` lines become `FunctionStart` / `Return` blocks, with the signature checked by `ParseFunctionSignature`
and a unique name from `VsUniqueFunctionName`. A shared function belongs to a small provider rule; others `requires` it and emit
`CallFunction`.

**References.** Object, Tag, File and Scene answers are written as the value a person would type. File answers must exist inside
the project.

**Parts.** Needed parts come from one typed table that replaces the word matching in `VsAddTemplateComponents`
(`editor/VisualScriptTemplates.hpp:782-802`). See section 7.4 for how they are added and undone.

**No wires between sections** in the first version. Sections talk through shared variables, shared functions and custom events
(`OnEvent` + `SendEvent`).

### 4.1 The gate

The same code runs for the page and the tests, on every generation:

1. `toText`; `NodeGraph::Parse` succeeds.
2. The checker runs on the graph **before** and **after**. A generation is blocked only by a problem that is **new** and sits on a
   block **this section owns**. Problems that were there before, and problems on hand-made blocks, are listed on the page and never
   block. An unfinished hand-made block or a wire the user cut cannot stop "Change answers", "Rebuild" or adding a section.
3. No banned block types among owned blocks.
4. Save, load, save gives the same text.
5. Generating twice gives the same text.
6. Entry order equals resolver order.

A generation that fails the gate is not applied and the user's graph is untouched. For a fresh rule with nothing hand-made, "new
problems on owned blocks" is the same as "zero problems", which is what the tests demand of every rule.

## 5. Dependencies and conflicts

`Resolve(setup, registry)` is a pure function: no clock, no random, sorted containers. Steps, always in this order:

1. **Answers** are checked against kind and range. Questions whose `when` is false are dropped, so a hidden answer cannot change
   the output.
2. **Requirements.** If a chosen rule provides the capability, fine. If not and the rule says `auto <rule>`, that rule is added
   with default answers and marked "added for ...". Otherwise a problem with a one-click fix. Two providers of one slot is a problem.
3. **Computed footprint.** The loader works out from each rule's body what it reads and writes: variables, events, tags, parts,
   keys, time scale. A rule that writes a variable or sends an event it did not declare through a slot or capability is refused at
   load, built-in rules included. Two rules whose footprints overlap with no declared relation are a problem ("both change score"),
   with no test run needed.
4. **Declared conflicts:** equal `claims` from two sections ("Up is already used by Move with keys"); `conflicts` lines; a slot used
   with two types; parts that cannot sit on one object, from the typed part table (Trigger with Solid).
5. **Recorded bans** from `bans.okayrule` (section 9.5).
6. **Order:** topological over requires / after / before; ties by `order`, rule id, section id. Never by click order.
7. **Merge:** slots declared once; parts unioned.
8. **Section ids:** `s<number>`, never reused (section 6.1). A saved setup's ids are local labels; applying it to a graph that
   already has sections always gives fresh ids.

The page greys a choice that would conflict and shows the sentence. The resolver also refuses it, so a saved setup cannot sneak one in.

A rule whose blocks belong to a switched-off module is shown as unavailable with the module's name. That is not a conflict.

## 6. Regeneration that keeps manual changes

### 6.1 Where the record lives

The record of what was generated lives in the `.okayvs` text, because undo is whole-graph text snapshots and embedded graphs have
no side file. It is written as **comment lines of a fixed shape, `#ob ...`**. Every released reader already skips `#` lines: the
game's parser, the content check that players and Live Updates use (`shared/GameContentValidators.hpp:42`), and older editors. So:

- No new line kind enters the frozen format, and no installed player refuses a generated graph.
- An editor from before 2026-12-09 that saves the file drops the marks, as it drops all comments. Since then the editor keeps
  comment lines and lines of unknown kinds (11.1), so a mark can outlive an edit made by an editor that keeps but does not yet
  maintain it; the "trust on load" rules below are what make that safe (a mark that does not reconcile is dropped).
- On export and on publish the `#ob` lines are stripped. They are editor records only.
- A test checks that every generated graph, as exported, passes the content check as released.

```
#ob 1 ids 57 s 4
#ob section s1 okay.core/pickup.score 1 "points=1;who=tag;tag=Player;sound=no" parts Trigger
#ob node 12 s1 add AddSceneVar live "{slot:score.total}" "Amount=1"
#ob node 14 s1 hide SetActive deleted "self" "On=0"
#ob node 15 s1 play PlaySound released
#ob wire s1 x touch 0 add live
#ob wire s1 x add 0 hide cut
#ob var score.total scene score s1,s3 "0"
#ob var patrol.speed object patrol_speed s4 "2" private
#ob frame s1 2 16 8 640 120 "Collect: gives 1 point(s), then hides" 5a1c
```

- **First line:** format version, the block-id high-water mark and the section-id high-water mark. Neither id is ever reused.
  Both come back with undo, because they are in the text.
- **`section`:** id, rule, rule version, answers, parts needed. The graph carries its own setup.
- **`node`:** one line per local name the rule generated, **whether or not the block still exists**. It holds the block id, the
  type in clear, a state, and the **base values** (field and each typed pin) as generated. Base values are stored, not hashes, so
  the preview can show old / mine / new. Slot references are stored as `{slot:...}`, not as the variable's name.
  States: `live` (managed), `deleted` (the user deleted it; a tombstone), `released` (the user took it over; the id stays as the
  anchor for the section's wires).
- **`wire`:** one line per generated wire, by local names and pin labels. States: `live`, `cut` (the user removed it).
  Wires with a hand-made end are **not** recorded. They are the user's.
- **`var`:** a shared or private variable, keyed by slot name, with its current name, the sections using it, the base default, and
  `adopted` or `private`.
- **`frame`:** the section's frame: its position in the list at save time, base rectangle and text, and a short hash of the frame's
  current line.

**Canonical form.** Base values are taken from the scratch graph's text after one save, load, save pass, so they are in exactly
the form a reload gives. Numbers are written by one locale-free routine (shortest decimal that reads back the same), used by the
writer, the marks and `toText`. Types are stored in canonical form (after the alias table).

**Trust on load.** A mark is trusted only if it reconciles: the block with that id exists and has that type (after aliases), or
the state is `deleted`; the frame at that position has that hash, or exactly one other frame has it. A mark that cannot be
reconciled is dropped and the thing counts as hand-made. Never the reverse. When a load-time upgrade changes a block (alias, Switch
pins, `:1597-1617`), the marks are re-based in the same step, so an upgrade is not a hand edit.

**Missing marks.** If the marks are gone, everything counts as hand-made. OkayBuilder can then only add new sections; it deletes
nothing. The page says "This part can no longer be changed by OkayBuilder".

### 6.2 What counts as the user's

Anything with no mark is the user's and is never touched, moved or deleted: hand-made blocks (also inside a frame), every wire
with a hand-made end, and hand-made variables. Position is never part of the record: moving a block is never an edit.

### 6.3 The merge rules

Regenerating one section (new answers or a newer rule version) is a three-way comparison per **unit**. A unit is small on purpose:
one block's type, one block's field, one typed pin value, one generated wire, one variable default, the frame text, the frame size.

MINE is the graph now. BASE is the stored base. NEW is a fresh generation in a scratch graph.

| Mine vs base | New vs base | Result |
|---|---|---|
| same | any | take new |
| changed | same | keep mine; the block stays managed |
| changed | changed to the same thing | keep |
| changed | changed differently | ask Keep mine / Use new, for that one unit; no answer means keep mine |

Further rules:

- **Wires merge as sets.** Generated wires are added and removed one by one by the table above. Hand wires are untouched. A
  generated flow wire and a hand flow wire on the same exit simply both exist (hide -> sparkle by hand, hide -> play generated).
  Only a real collision asks: a value input holds one wire, so a hand wire into an input the rule also wires asks about that one pin.
- **Deleted stays deleted.** A local marked `deleted` is never made again, whatever the rule version, unless the user presses
  "Bring back". A local the new rule version adds has no mark, so it is made. That is how a user's deletion and a rule's addition
  are told apart.
- **A new block whose source is gone.** If a new block would be reached only through a deleted or cut thing, it is not made
  silently. The preview shows "this new block has nothing to run it" with Restore the deleted block / Skip the new block.
- **Released stays one block.** A released local is never made a second time. New wires that name it attach to the released block
  by pin label, or are listed as "will not be connected".
- **Keep mine on a both-changed unit** keeps the block managed for its other units. Only "Make this block mine" releases a block.
- **A hand-made wire on any side of a generated block protects it.** Before a block is removed or replaced (regeneration, a rule
  that no longer makes it, Remove section), all four wire directions are scanned. If any wire has a hand-made end, the block is not
  "untouched": the preview lists each wire ("your block Branch will lose its input from Compare") and the default is to keep the
  block and release it.
- **A block the rule no longer makes** is removed if untouched; if edited or wired by hand it is kept and released.
- **Ids are kept** when section, local name and type match, so breakpoints and running state survive.
- **Answers read back.** When a hand-changed value sits on a pin that is the direct image of one answer (`D add Amount {v:points}`),
  the page shows the answer as "changed on the block: 5" and offers "use 5 as the answer". Setup and graph then agree. A setup saved
  from a graph with kept hand edits says so and lists them.
- **Variables.** A slot keeps its identity when renamed: `renameVar`, `setVarType`, `setVarScope` and `removeVar` update or flag
  its mark in the same call, and new blocks use the current name. A rename is not a hand edit of every block. A hand-changed default
  is a three-way unit. A hand-changed type or scope of a slot is a problem on the page, not a silent second variable.
- **Tombstones go away** only with Remove section or "Make it mine".

**Remove a section:** untouched owned blocks, owned wires and the frame go; edited or hand-wired ones are listed and kept by
default; a shared variable goes only when no other section and no hand-made block uses it, and never if adopted.
**Make it mine:** drops the section's marks. Its private variables are marked as no longer private, so a later section cannot adopt
them; the same on paste of owned blocks (a pasted copy is hand-made).

### 6.4 What other editor actions do to ownership

| Action | Rule |
|---|---|
| Move a block | nothing |
| Rename a variable | the `var` mark follows; blocks are not edited |
| Change a variable's type or scope | flagged on the page |
| Delete a block (also with neighbours rejoined) | the mark becomes `deleted`; rejoining wires are hand-made |
| Duplicate, copy and paste | the copy has no marks |
| Put a block on a generated wire | the wire becomes `cut`; the two new wires are hand-made |
| Collapse to Function | the collapsed blocks become `released`; asks first if they are owned |
| Quick fix / Fix every problem | a changed unit is a hand edit like any other |
| Alias or upgrade on load | marks re-based; not a hand edit |
| Edit or resize the section's frame | text and size are units; the frame only grows by itself, and only if the user has not resized it |

Each row has a test.

### 6.5 Preview, apply, undo

Preview uses `VsDiffGraphs` on a scratch copy and lists the rows in plain words, with the questions above. Apply is one undo step.
Undo restores the marks, because they are in the text.

**Properties proven in every fast-tier case** (Stage 4, the architecture gate):

- Regenerating with the same answers changes nothing, also after save and reload in a fresh graph (zero edited units), and once per
  load-time upgrade path.
- A seeded hand edit followed by one changed answer is still there. Edits: change a value, delete a generated block, cut a generated
  wire, drop an unwired block, add a block wired to each generated output and each flow input, move a block, rename the shared
  variable.
- Delete or release, save, reload, regenerate twice: the block count does not change.
- No hand-made block loses a wire without a preview row.
- Undo returns the exact earlier text.
- Regenerating in place and generating fresh give identical owned lines in identical order, for random add / remove / change
  histories (deep tier).

If these cannot be made reliable, work stops and the owner is told before any more rules are written.

## 7. Layout, guided flow, setups, undo, play

### 7.1 Layout, groups and comments

Computed, never typed into rules, and pure (no window). Built on `VsAutoArrange` (`editor/VsCanvasTools.hpp:87-134`) and `VsEstBox`
(`editor/VisualScriptEasyOps.hpp:32`), both moved to the engine.

- One lane per section, stacked top to bottom in resolver order with a fixed gap. A section added to a graph with content goes
  below everything, clear of hand-made blocks (`VsFreeCorner`).
- Inside a lane: one row per event chain; flow blocks left to right; value blocks one column before their first reader. Positions
  are snapped and written as whole numbers, so the same setup gives the same positions.
- One comment frame per section, sized from its blocks plus a margin, text from the rule's `NOTE`, colour by topic.
- Two pure helpers replace UI-bound code and serve both the menu and OkayBuilder: `ArrangeNodes(graph, ids)` and
  `FrameAround(graph, ids, text, colour)`.
- **Regeneration never moves a block that exists, except as a whole.** New blocks are placed with the same collision check the
  fresh layout uses, against all blocks and frames. If the lane cannot hold them, the sections below move down as whole units
  (owned blocks plus hand-made blocks inside their frames), shown as one preview row ("2 parts will move down"). Nothing overlaps.
- "Tidy this part" is a separate button.
- Tested after every generation **and every regeneration**, with seeded hand blocks beside generated ones: no two boxes overlap by
  estimate; every generated block is inside its frame; no frame overlaps another frame or a hand-made block.

### 7.2 The guided question flow

A page of the existing Visual Script window, in place of the Recipes and Templates boxes
(`shared/VisualScriptAppImpl.hpp:182-183`) and reached from the start cards. All logic is in the engine-side `builder::Session`; the
page only draws. On-screen label, owner to confirm: **"Build it for me"**, tooltip "Answer a few questions and get a visual script
you can edit".

- Step 1, "What should this object do?", lists rules under the existing headings (`kVsIntents`).
- Then one card per chosen rule with its questions. A question shows only when its condition is true. Conditions read earlier
  answers, other cards and the object (section 3.1), so cards do not ask what another card already knows.
- Widgets are the ones the app already has per kind (`shared/VisualScriptAppFields.cpp`); choice lists from `VsGatherChoices`.
- Problems from the resolver sit beside the card that causes them, in the rule's own sentence, with a one-click fix where one exists.
- Auto-added rules show as "also adds: Keep a score".
- After Apply the page shows "In this script": one row per section with Change answers, Rebuild, Remove, Make it mine, and how
  many blocks were changed by hand. Adding or removing functionality is adding or removing a section.

### 7.3 Preview

The plan is generated into a scratch graph, never the edited tab, and only when an answer changes. It is drawn read-only by a
drawing function split out of `drawCanvas` that takes (graph, view, rectangle, flags). Against an existing graph the page lists the
change rows in plain words.

### 7.4 Apply, undo and redo as one step

A new `VsBeginChange(st, label)` / `VsCommitChange(st)` pair makes Apply exactly one undo step. Undo and redo are the existing
`VsUndo` / `VsRedo`.

**Parts on the object are in the same step.** The section line records the parts it needs. In the editor, Apply goes through a host
hook that adds the parts through the editor's scene undo, paired with the graph step: undoing one undoes the other, and redo
replays both. Nothing removes a part except that paired undo or the user's own click. On every load, undo and redo, the page and
the existing pre-Play check derive "needs: Trigger (Add)" and "no longer needed by this script: Trigger (Remove)" from the section
lines and the object, so the same graph put on a second object says what that object lacks. If Apply would turn a solid object
into a trigger, the page says so before applying ("things will pass through this object"). Test: apply, undo, the object's digest
equals before.

### 7.5 Saved setups

`okaybuilder 1 setup` text in `<project>/Assets/Builder/setups/` and a per-user folder. Lines: pack ids and versions, then
`use <label> <rule id> <version>` and `set <label> <name> <value>` in a fixed order. The same text is the test case format.
`QbPreset` stays for single Quick blocks. No third store.

### 7.6 Check and play

"Check" calls the existing `CheckNow` / `ProblemLines`. "Play" is a new host hook `Config::startPlay` beside `Config::stopPlay`:
the editor attaches the graph, adds the needed parts and starts Play, which already publishes the open graph
(`PublishOpenGraph`). The standalone Visual Script program says plainly that playing needs the editor.

Headless: `vs.build`, `vs.build_preview`, `vs.build_rules`, `vs.build_test` beside `vs.add_recipe`. `vs.recipes` and
`vs.add_recipe` stay as names that call them. The phone editor draws from `vs.inspect` and edits through these commands
(`rust/src/launcher_app/editor/logic.rs:2-6`), so it gets the same Session. In headless use, a both-changed unit keeps mine and is
reported in the result.

## 8. Extending it

Adding a behaviour is adding one rule file with its scenarios. Nothing in the resolver, writer, layout, page or harness names a
rule.

The owner's later areas (movement, combat, NPCs, inventory, crafting, vehicles, building, multiplayer, UI, quests, interactions)
mostly become rules that place the high-level blocks and parts that already exist (`NodesGameplay.hpp`, `NodesCombat.hpp`,
`NodesInventory.hpp`, `NodesStory.hpp`, `NodesBuild.hpp`; HealthStat, Inventory, Crafting, QuestLog, VehicleController). Where a
job exists only as an Action List step, the block is added to Visual Scripting first; the rule waits. General-purpose logic is
small rules for "when X, only if Y, do Z".

Growth of the body language is gated: `FN` and `REPEAT` are in from Stage 3; nothing else without a design note.

Versions are explicit: `okaybuilder 1`, `#ob 1`, a version per rule. A section stores its rule version; a newer one shows "an
update is available for this part" and goes through the normal preview. A rule may carry `upgrade <old version> <answer> ->
<answer>` lines. Local names stay stable across versions so hand-made wires survive. A version bump must come with the frozen
earlier generation (section 9.7).

### 8.1 Rule packs from other developers (later)

A folder under `<project>/Assets/Builder/packs/<pack>/` with a `pack` file and rule files. `LoadPack` / `UnloadPack` with a
revision counter, in the shape of `RegisterNodeType`.

- **Data only at first.** The first pack version may use built-in and already-registered blocks only. A pack that carries
  custom-block scripts is shown as "contains code" and needs an explicit allow per project. This is recorded as an **open security
  item** to settle before Stage 9, not a footnote: no sandbox exists for custom-block scripts today.
- A pack is refused at load, with file and line, if any rule fails the checks ours pass (pins resolve, defaults generate, gate
  clean, no banned blocks, has scenarios, footprint declared, the mutation check with a small budget). The loader has size and
  count limits and is fuzzed.
- Names are forced into the pack's prefix: capabilities, private variables, events. Bare names are refused in pack rules.
- A pack's ban file may only hold lines where at least one side is that pack's own rule. Other lines are dropped and reported.
- A pack's recorded results are not trusted as shipped. On load the editor compares the built-in rule versions the pack was tested
  with to the installed ones, and re-runs the pack's pair scenarios against changed rules locally, in the background, bounded and
  offline. Until then those combinations are offered one at a time with "not tested together". The same for two packs with
  overlapping footprints.
- Sharing must not need GitHub (rule 19b). The channel and signing (libsodium, rule 18) wait for the owner.

A generated graph works without its pack, because its blocks are ordinary blocks. Only "Change answers" for those sections is
unavailable, and the page names the missing pack.

## 9. The mass-testing system

One program, `tests/test_vs_builder.cpp`, with several ctest entries of the same binary (compiling is what CI pays for). Data in
`tests/builder/`. It is built on `PlayTest`, `okaytest::Sandbox` and one shared helper header that replaces the copied Attach /
Tick / Keys helpers.

### 9.1 What one case does

A case is a setup text. Resolve it. If refused, the reason must be a declared conflict or a recorded ban. If accepted:

1. **Validity:** the gate (section 4.1) and the layout checks.
2. **Compilation:** the graph loads in the runtime, and the OkayScript export runs. Export is a gate with a ratchet: a checked-in
   list says, per rule, which blocks the export cannot write; the list may only shrink; a new export problem for a rule fails. A
   rule on the list shows "will not work in an exported game yet" on its card.
3. **Execution:** each member rule's scenarios run in a fresh `PlayTest`; no run-time error (`SetRuntimeErrorHook`), no log problem.
4. **Behaviour:** the expectations (9.2).
5. **Compatibility:** the regeneration properties (6.5), golden files and the version corpus (9.7).

### 9.2 Proving behaviour in combination

A scenario's author knows nothing about the other rules. So:

- **Proof by difference.** A `holds always` check is measured as a difference. The harness runs the combined graph twice with the
  same inputs: once whole, once with that section left out. The expectation is on the difference ("the score rose by 1 more than
  without me"). This is the method `tests/test_vs_registry_effect.cpp:553-577` already uses.
- **Not provable together.** Each scenario says what it uses and disturbs. If another member reacts to what a scenario disturbs or
  uses (the same touch, stopped time, a hidden object), that scenario is not run in that combination. The pair is reported as "not
  provable together". That is a third state: it is **not** a ban and does not grey the choice.
- **What counts as broken.** A failure becomes `broken` only when the difference run fails and each rule passes alone. An
  absolute-value failure alone is reported as "scenario not composable", against the scenario, not the rule.
- **The scene** for a case is `self` with the union of parts, plus each rule's own private objects.

### 9.3 Proving the scenarios can fail

- **Mutation tier.** For each rule the harness makes small wrong versions of the generated graph (drop one flow wire, swap two pin
  values, change a number by a large factor, replace a key name, drop a block) and re-runs the rule's scenarios. Every mutant must
  fail something. Survivors are listed by rule line: "this line is not checked by any scenario". The count per built-in rule is
  stored and may only go down. A new rule with a survivor on a flow wire or an answer-carrying pin fails.
- **Every answer matters.** For each question the harness runs a scenario with two values of that answer; the scene digest must
  differ.
- **Flake gate.** A new or changed scenario runs three times at different places in the batch before it is accepted. A difference
  is `flaky.scenario` against the scenario, never a ban.
- Physics scenarios compare with tolerances and orders and run on Linux in the fast tier; the Windows job runs the physics-off
  subset and the stored cases.

### 9.4 Which combinations, with a fixed budget

Counts are not a hope. The rules:

- **Pairs are generated only between rules that can interact:** they share a capability, a slot, a claim family, an event kind or a
  part. Rules with disjoint computed footprints are proven independent once, by the static check plus a small sampled run.
- **Precheck tier (every push):** changed rules alone with every choice value and min / default / max numbers; changed rules
  against their interaction neighbours; every stored case. "Changed" is a hash of the rule file plus a hash of the builder core. A
  core change runs a fixed seeded sample sized to 120 seconds and prints how many pairs it skipped.
- **Full pair matrix (main and nightly):** several ctest entries sharded by pair index (`--shard i/n`), so more rules add entries,
  not time per entry. It prints `covered X of Y pairs`; below 100% fails.
- **Deep tier (nightly or by hand):** all triples of interacting rules, seeded random sets up to five rules, edge numbers, random
  hand edits before regeneration, random add / remove histories. **At least 2,000 cases per night is a requirement.** If that
  cannot be met in budget, Stage 5 fails and the format changes before more rules are written.
- Regeneration properties run per rule alone plus a sample, not per pair.
- One scene set-up per setup, scenarios back to back with a reset. A running total of pairs and triples ever covered is kept, so
  "thousands" is a reported number.
- The seed is the date-based run number, printed first and accepted back through `OKAY_BUILDER_SEED`. Every night covers new sets
  and any night can be replayed.

### 9.5 Failures: cause, shrinking, records, bans

- **Cause.** A stable dotted code (`build.pin_name`, `check.type`, `run.error`, `expect.var`, `expect.once`, `export.cannot`,
  `leak.state`, `leak.order`, `flaky.scenario`). `VsIssue` gains a `code` field. A failure's **identity** is code + rule id + rule
  file line + expectation name; the writer's block-to-rule-line map gives the line.
- **Shrinking** (our own code). It works on the resolved plan: drop one rule (auto-added rules count as part of their parent), reset
  one answer to its default, shorten the scenario list. A candidate is kept only if the whole identity is the same. A visited set
  stops cycles; a step cap and a time cap print "not minimal". The final case is confirmed by running it alone as the first case of
  a new process.
- **Grouping.** Failures with the same identity are one record with a count and three example cases. If one identity covers more
  than a set number of distinct pairs, it is a **core failure**: no ban lines, the run is red, the page is untouched.
- **Ban lines** are written only for the minimal case, only when each rule passes alone and the identity names a rule line. Never
  for gate, core or leak codes. A line reads
  `<ruleA>@<version>[answer=value] + <ruleB>@<version> core@<n> <date> <broken|incompatible> <code> "<plain reason>" <case file>`.
  `broken` shows as "Does not work together yet"; `incompatible` shows the real reason.
- **How a broken combination is switched off without waiting for a person.** The deep tier never turns the run red for a new
  combination failure. It uploads the shrunk cases and the new ban lines as a workflow artifact, prints each setup in full in the
  summary with the seed, and adds one comment on the bug issue (#888 format). The next session takes the ban lines in with one
  command; the choice is greyed from the next test build. Only regressions of recorded cases, core failures and coverage below 100%
  are red.
- **How a combination is switched back on.** A ban whose rule version or core version no longer matches is not trusted: the fast
  tier re-runs exactly those cases first. A ban whose case now passes is removed by the update run; in CI it is a printed notice
  with the line to delete, **not** a failure. So fixing a ban never turns an unrelated change red.
- **Age limit.** A `broken` line older than 14 days fails the nightly run until it is fixed or turned into `incompatible` with a
  reason a person wrote. The count and the oldest age go on STATUS.md's known-problems line by the change that adds one.
- **Claims are re-proven.** Nightly, pairs refused by a claim are also run with claims ignored. A claim that never causes a failure
  across the whole matrix becomes a failing check, so over-blocking is fixed, not just reported.
- **Repair** is done by a person or an agent: fix the rule (the ban goes, the case stays and must pass), or declare a real
  incompatibility. Automatic rewriting of rules would not be deterministic or reviewable.

### 9.6 State that leaks between runs

- One engine-side `okay::testing::ResetProcessState()`, used by `tests/test_vs_registry_effect.cpp` and the new helper. Every
  process-wide store registers in it. A test fails when a static store in the visual scripting or gameplay code is not registered.
- **Leak check per case.** Before each case a fingerprint of process state (time scale, pause reasons, global variable count,
  scene-variable map size, registry revision, save keys) is compared with the clean value. A difference fails as `leak.state`,
  naming the **previous** case.
- A failure that only happens after another case is `leak.order` against the harness, never a ban.
- The stored cases run in two fixed orders nightly; results must be equal.

### 9.7 The regression store and compatibility

- `tests/builder/cases/`: every shrunk failure as a setup plus its expected result. Replayed in the fast tier for ever.
- `tests/golden/okaybuilder/`: for each built-in rule with default answers, the generated `.okayvs`. Compared on Linux **and** in the
  Windows test job, so the output is the same text on both.
- `tests/builder/versions/<rule>@<n>/`: when a rule's version goes up, the earlier generation is frozen with a seeded hand edit. The
  fast tier regenerates it with the newest rule; the hand edit must survive and the scenario must pass. A version bump without a
  frozen predecessor fails.
- A golden with its `#ob` lines stripped must regenerate as add-only and delete nothing.
- A stored setup from every earlier format version must still load or give a plain sentence.
- `tests/builder/fixtures/`: two test-only rules that clash on purpose prove shrink, record, ban and the greyed choice end to end.
- A few multi-rule graphs are generated at test time from stored setups into the export check (`tests/export/`).
- A small fixed slice (rules alone, stored cases, regeneration properties) is its own ctest entry on the sanitizer list, with a
  measured time. A fuzz entry feeds broken rule, pack and setup text to the loader.

Not provable headless, said plainly: real window input and network delivery. Those events are raised through engine callbacks.
That proves the graph, not the engine's delivery.

## 10. The first behaviours

Stage 3 starts with the first three. Exact block types and pin labels for the others are taken from the existing recipe and
template graphs when the rule files are written.

1. **Keep a score** (`okay.core/score.keep`). Provides the shared score variable. Proves auto-added dependencies.
2. **Move with keys** (`okay.core/move.keys`). Asks which keys (arrows / W A S D / my own, with four key questions shown only for
   "my own"), speed, and left-right only or all four. It is the body of `QbMoveWithKeys` (`QuickBlocks.hpp:119-126`). Claims
   `moves:position` and each key. Proves contextual questions, `IF` and value wiring.
3. **Collect on touch** (`okay.core/pickup.score`). The worked example. Two sections with different tags on one object must both
   add to one score.
4. **End the game** (`okay.core/game.end`). A provider that owns a graph function `EndGame(result: Text)` (remember the outcome,
   stop time or load a scene). Proves `FN`, a shared function and `CallFunction`.
5. **Win at a score** (`okay.core/goal.score`). Asks the target. Needs the score and End the game. Runs after the score changes;
   carries the reversed-order scenario.
6. **Hurt on touch, lose at zero** (`okay.core/health.hurt`). Asks the tag and how much. Needs part Health and End the game. Proves
   a second caller of the shared function.
7. **Go between points** (`okay.core/move.waypoints`). Asks a list of points and a speed. One block per point through `REPEAT`.
   Claims `moves:position`, so with Move with keys the page says "Both move this object" before anything is generated.
8. **Jump on key** (`okay.core/jump.key`). Needs part Rigidbody; claims its key. If headless physics makes it unreliable it is
   swapped for "Count down then lose" and the swap is reported plainly; then "Collect on touch" with its real touch is the physics
   proof.

Rules 4 and 7 are there so the architecture gate (Stage 4) is passed with functions and repeated blocks in it.

## 11. Stages, in dependency order

| Stage | What is done | What it proves | How it is tested |
|---|---|---|---|
| 0. Measure and claim | Claim on #422. These notes. Failing tests for the checker gaps and for Action List score vs scene score. Cost of one generate + check + play run. Same case twice with state fingerprints. | The numbers every later count rests on. | The new failing tests; timings written into this note. |
| 1. Names and marks | Block names for the first rules settled (owner decision 2). The editor reads, maintains and writes `#ob` lines; ids never reused; export and publish strip the lines. Nothing writes sections yet. | The record survives save, load and undo, and released players are unaffected. | Save-then-load of all 72 repository graphs is identical; a marked graph passes the content check as released. |
| 2. Make the existing system ready | The model moved to the engine (one mechanical change); one block table with flow exits, labels and required flags; `PinIndex`; checked calls; `VsMergeFragment`; checker additions with codes; tests for the hand-kept lists; pure arrange and frame helpers; undo begin / commit; shared test helpers and `ResetProcessState`. | Nothing changed in behaviour. | The whole `vs_*` suite; each new checker rule first run over every repository graph and fixed until nothing turns red. |
| 3. Core with three rules | Rule loader, the one body parser (Quick blocks switch to it), setup format, resolver with footprints, writer, layout, gate, marks written. `FN` and `REPEAT`. Driven only by `vs.build`. Covered Quick blocks point at their rules. | The rule format fits real blocks and pin labels; one body per behaviour. | Rules entry, goldens on Linux and Windows, `vs_quick_blocks` unchanged. |
| 4. Regeneration: the architecture gate | Analyze, per-unit merge, tombstones, wire scan, variables by slot, frames, parts with paired undo, layout after regeneration. Rules 4 and 7. | Manual changes survive. | Every property in 6.5 and every row in 6.4. **Stop and tell the owner if this cannot be made reliable.** |
| 5. Combinations | The remaining first rules; scenario runner with difference runs; mutation tier; pair generation; shrinker; cases; bans; ratchets; fixtures; deep tier; sanitizer slice; fuzz; export ratchet. | Thousands of graphs can be tested inside the budget. | 100% of interacting pairs; at least 2,000 deep cases a night; the fixture conflict end to end. |
| 6. The page, with the overlap removed | "Build it for me" in the Visual Script app: questions, preview, change list, Apply, section rows, saved setups, Check, Play. **In the same change**, the recipes and templates the first rules duplicate (move, jump, collect, patrol, win, health) are converted and their old entries deleted. Ships on (rule 17). | A person with no programming knowledge gets an editable script. | App tests through the page's hooks. Unverified until seen running in the editor on Windows. |
| 7. One registry | The rest of the 16 + 5 + 30 recipes and templates become rules and setups in batches; the three tables, `tpl::G` and `recipe::Rule` are deleted; start cards and menus read the registry. | No second list remains. | Each batch keeps its behaviour test as a scenario. |
| 8. Widen | Areas one batch at a time, adding missing blocks to Visual Scripting first. Optional "share the start blocks" (section 12, limit 9). | New rules need no redesign. | Each batch through the same tiers. |
| 9. For other developers | "Make a rule from this script", packs, load checks, local re-testing, upgrades. Distribution and signing wait for the owner. | Rules can be made and shared. | Pack load tests, fuzz, the open security item closed first. |

Every change carries `Speed:` (generation runs only on change; per-graph cost from Stage 0; no measured path slower) and
`Security:` (rules are data, no code runs on load, size limits, File answers kept inside the project) lines. No `<mutex>` or
`<thread>` in the new headers (rule 21a).

### 11.1 Stages 0 and 1 as built (2026-12-09)

Built on Linux, Release, and run there. Not run on Windows; the editor program itself was not built or opened.

**Stage 0, measured.**

- **The checker gap was real.** Before the fix `ValidateGraphText` said nothing at all about a value wire into an input the block
  does not have, a value wire from an output it does not have, or a flow wire from an exit it does not have (three graphs, zero
  problems each). It now gives a warning for each, with a code that never changes: `wire.input.missing`, `wire.output.missing`,
  `flow.exit.missing` (`VsIssue::code`, new; the other checks have no code yet). Value pins are counted from the pin-type table.
  Flow exits are counted from the node the game itself builds (`VsNode::ExecOutCount`), so no second list of exits was needed for
  this. Function blocks, Quick blocks and custom blocks are not judged; an old Switch file's Default on exit 4 is allowed.
- **They are warnings, not errors** (safe default; the owner or the gate can tighten it). An error would make installed players
  refuse a downloaded graph, and the value-pin count rests on a hand-kept table. OkayBuilder's gate reads the codes, not the severity.
- **Nothing that was clean turned yellow.** All 72 `.okayvs` files in the repository, the 16 + 5 recipes and the 30 templates give
  none of the three (`vs_saved_graphs` now checks this on every run). The same test checks that the editor's pin list and the
  pin-type table agree on the number of value pins for every block: they do today (0 differences).
- **Cost of one case** (build the text with the editor's model, check it, attach it to an object, run 60 frames with `PlayTest`,
  take `DigestScene`), mean of 100, Release, on the shared build machine while other builds ran: **about 0.3 ms for a 9-block graph
  and 0.7 ms for 72 blocks** (two runs: 0.24 and 0.35 ms; 0.64 and 0.84 ms; in the slower run the check was 0.04 / 0.28 ms and
  the 60 frames 0.27 / 0.35 ms). So 2,000 cases cost about 2 seconds of running; compiling the test program is the cost
  that matters, as the audit said. `tests/test_vs_builder.cpp` prints the numbers on every run.
- **Same case twice** gives the same scene fingerprint, the same variable values and the same position, and one frame more gives a
  different fingerprint. (The fingerprint still does not cover variables; the test compares them beside it.)
- **Not done in Stage 0:** the failing test for Action List score against scene score, and the claim on #422.

**Stage 1, file safety. What the editor writes follows section 6.1: only comment lines.**

- **The editor never writes a line kind a released player refuses.** Its one record so far, the id high-water mark, is the
  comment line `#ob ids <n>`, right after the first line. A game or a player's content check from before this change skips it as
  a comment: no warning, no refusal. A test checks that a graph saved after "add a block, delete it, save" holds only the old
  line kinds plus comments, and that the game loads it with no warning. (6.1 sketches one first line, `#ob 1 ids 57 s 4`; the
  version and the section mark join it when something writes sections. Today the line is `#ob ids <n>` alone.)
- **The record is written only when it carries information** (the next id is more than "highest id + 1", that is, after the
  highest blocks were deleted). A graph that never had its last block deleted saves exactly as before.
- **Ids are never reused across a save.** On load the next id is the larger of the record and "highest id + 1". Undo and redo
  are text snapshots, so the value comes back with them. A `#ob ids` line of any other shape is kept as a comment, not read.
- **The editor now keeps comment lines**, which it used to drop on load: every `#` line except its own first line and its own
  `#ob ids` line is kept as read and written back after everything else, in file order (`VsEditGraph::keptLines`). So `#ob`
  records survive this editor even before it maintains them, and a person's notes in a file survive a save (they move to the
  end of the file on the first save, then stay put). An editor from before this change still drops them, as 6.1 says; that is
  the safe direction. Lines of a kind the editor does not know are kept the same way.
- **Read, not written: four layout-only line kinds**, `format`, `ids`, `section`, `own`. The game's parser (no warning), the
  editor's checker key (`VsCheckKey`) and the content check skip them exactly like `pos`, `comment` and `knot`, and the editor
  reads `ids <n>` as the same record (and saves it as the comment). This costs nothing and lets a later release switch to line
  kinds once no player from before this change is in use. One list says what the kinds are (`okay::vs::IsLayoutLineKind` /
  `IsGraphLineKind`, `VsTypes.hpp`); the parser and the content check both read it, so they cannot drift apart again.
- **`nodelib` and the content check.** The check's list really had no `nodelib` (audit 1.2), so a downloaded graph with custom
  blocks is refused. It was **left refused, on purpose, with a test**: a `nodelib` line makes the loader read a script by path,
  custom-block scripts can be Lua or C#, and those files do not go through the content check. Whether to allow it is a security
  decision (rule 2b), not a format fix.
- **The phone editor** has no reader of `.okayvs` text (`rust/src/launcher_app/editor/logic.rs` draws what `vs.inspect` returns and
  edits through `vs.*` commands), so it keeps unknown lines exactly as the desktop model does. Nothing was changed there.
- **A side effect to know:** a line of a kind nobody knows used to vanish at the first save. It now stays, so the game's "ignoring
  unknown line" warning for it repeats on every load until someone removes the line.
- **Not done in Stage 1:** block names (owner decision 2), stripping `#ob` lines on export and publish, anything that writes
  section, node, wire, var or frame records.
- Tests: `vs_saved_graphs` (every repository graph, recipe and template saves, loads and saves as the same text; the only lines
  kept are comments), `vs_editor_model` (a file with comments, `#ob` records, the four kinds and unknown lines round-trips byte
  for byte, through the loading-bar loader too; the game runs it with no warning for the four kinds; ids; the saved text has
  only old line kinds and comments), `content_validators`, `vs_easy_ops`, `vs_types` (the three codes).

**What the owner's request does not get until when.** A page to click: Stage 6. Functions made automatically: Stage 3.
"Thousands of graphs": Stage 5. General-purpose logic and the larger areas: Stage 8. Developer-made rules: Stage 9.

### 11.2 The rest of Stages 0 and 1 as built (2026-12-09, second pass)

Built on Linux, Release, and run there. Not run on Windows; the editor program was not built or opened. Earlier sections are left
as written; where this pass did something they do not say, it is here.

**Stage 0: one score or two. Answer: two, recorded as a known gap.** The test was written first expecting one shared score, and
failed in both directions (`vs_builder`):

- A visual script's score blocks (Add To Score, Set Score, Get Score; `GpScoreAdd`, `NodesGameplay.hpp`) keep the **scene
  variable** `score`.
- The ready-made Collectible (`NoCode.hpp`) and the HUD text `Score: {score}` (`UITextBind`) use the **Action List variable**
  `score`.
- So a script's score does not show on the ready-made HUD text, and a ready-made pickup's points are not seen by a script's "Win
  when score reaches". The test now keeps "two scores" true (`kOneScore = false`), so the change that joins them must flip it.
- **Not fixed here.** The design asked only for the test, which store should win is a decision, and OkayBuilder's own rules do not
  depend on it (their score is a scene-variable slot, 3.3). Decision to take: join the two (suggested: the score blocks and the HUD
  read one store), or document them as two.

**Stage 1: block names (owner decision 2; default taken: rename, with aliases).** Six blocks, the ones the first three rules use
whose names copy another engine's script API, plus the two other area events so the family reads alike. The new words are the
OkayEngine API's own (`docs/scripting/okay_api.md`, `scripts/okay_api.json` removed-name table):

| Old block (still loads) | New block | Title now | From the API word |
|---|---|---|---|
| `OnTrigger` | `OnOverlapBegin` | On Area Entered | `on_overlap_begin` |
| `OnTriggerStay` | `OnOverlapContinue` | On Still in Area | `on_overlap_continue` |
| `OnTriggerExit` | `OnOverlapEnd` | On Area Left | `on_overlap_end` |
| `SetActive` | `SetOn` | Switch On Or Off | `Okay.Objects.set_on` |
| `Translate` | `MoveByXYZ` | Move By X Y Z | `Okay.Transform.move_by` (`MoveBy` is already the one-vector block) |
| `DeltaTime` | `FrameTime` | Frame Time | its own plain title, "Get Frame Time" |

- **One alias table** (`CanonicalNodeType`, `engine/src/VisualScript/VsBuiltins.cpp`). The game builds the old names; an old
  file's `entry OnTrigger 3` runs under the new event name (`NodeGraph::Parse`); the checker and the pin table read an old name as
  the new one (`ValidateGraphText`, `SignatureFor`); the editor turns an old name into the new one when it adds or loads a block,
  so the next save writes the new name (a load-time upgrade, as 6.1 expects). A saved Move Turn Or Resize block that chose
  "Translate" now shows "MoveByXYZ" (`QbUpgradeFields`). The old titles stay as search words.
- **Left as they are, on purpose:** the repository's example graphs and scenes (they load through the aliases, which tests them,
  and are converted when someone saves them in the editor); the engine-API blocks such as `Transform.Translate/3` (made from our
  own C++ `Transform::Translate` by the bindings); C++ class names; Action List step names.
- **Not renamed yet** (the rest of the family named in decision 2): `SetTimeScale`, `LoadScene`, the collision events
  (`OnCollision...`), the mouse events, `OnLateUpdate`, `OnFixedUpdate`, `OnDestroy`, `OnEnable`, `OnDisable`, `SendMessage`.
  `OnUpdate` and `OnStart` are already the API's own words (`on_update`, `on_start`). Each is renamed the same way with the rule
  that first uses it (Stage 5), before a rule file holds it.
- **What it costs:** a graph saved by this editor uses the new names, which a game built before this change does not know. That is
  true of every new block: an exported game ships its own matching player; Live Updates content that uses a newer block needs
  `--min-app` set to this release (`docs/design/live_updates.md`). Opening and saving an old graph is enough to make it use the
  new names.

**Stage 1: `#ob` records stripped on export.** `vs::IsEditorRecordLine` / `vs::StripEditorRecords` (`VsTypes.hpp`) remove every
`#ob` line and keep every other byte. `buildpipe::ShipFile` (`BuildPipeline.hpp`) copies a file into a game being built: a `.okayvs`
without its records, anything else byte for byte; both copy loops of Build Game use it (the desktop build and the data-only exports).

- **Publish (Live Updates)** sends a folder's files exactly as they are, because the manifest signs each file's SHA-256. The folder
  is normally an exported game's data, which has no records. A hand-made folder is published as it is; its records are comment
  lines every reader skips (11.1). Changing the files under a signed manifest was not done.
- **Not stripped:** a graph embedded in a scene file (the scene's `visualscript` field) keeps its records in the exported scene, as
  comments the game skips. Today the only record any code writes is `#ob ids <n>`.

**Tests** (all in `vs_builder`): the score check above; for each of the six names, old and new resolve the same way in the alias
table, the pin table, the game's node maker and the editor (add, load, save writes only the new name, no editor entry left under
the old name); an old-name graph with a trigger event, Translate, SetActive and DeltaTime checks with the same number of problems
as its renamed copy, loads, and runs (the frame time adds up, the event fires under the new name, the object moves by 2 and
switches off); the Quick block field upgrade; the record line rule; strip keeps every other line byte for byte, with Windows line
ends too; `ShipFile` strips a graph, copies another file byte for byte, over an existing file, and fails on a missing one; the
content check passes the marked and the shipped graph.

**Results.** First run of `vs_builder` with the one-score expectation: 120 checks, 2 failures (exactly the two score directions;
every name and strip check passed). After recording the gap: 120 checks, 0 failures. 68 test programs that use the graph model,
the score blocks, the node table, export or the content check were built and run (every `vs_*` program, `content_validators`,
`build_pipeline`, `physics_queries_ext` (it loads the old `OnTriggerStay` name), `action_graph`, `visualscript`, the OkayUI
Visual Script app tests, `examples_work`, `okay_api`, `automation` and others): all pass, after one fix. `vs_names` failed first on
the title "On Still In Area" (its rule: small words stay lowercase); the title is now "On Still in Area" and `vs_names` passes.
Syntax-checked with g++ and MinGW: the changed engine, editor and shared files. Not built: the editor, launcher and player
programs; nothing run on Windows; Build Game itself was not run (`ShipFile` is tested directly).

**Stage 2 not started.** It is a large, separate change (the model's move to the engine, one block table for about 1,100 block
types, checked calls, the merge function, undo begin / commit, the shared test helpers). It was not begun, so no stage is half built.

### 11.3 Stage 2 as built (2026-12-09)

Built on Linux, Release, and run there. Not run on Windows; the editor, launcher and player programs were not built or opened.
Changed files were syntax-checked with g++ and MinGW. All six items were done, each as its own commit, in the stage's order.
Nothing changed in what a person sees or what a game does, except the three new checker warnings below.

1. **The editable graph is in the engine.** `VsEditGraph` with its blocks, wires, frames and knots, the `.okayvs` reader and
   writer, the pin types of a block in a graph (`VsOutPinType`, `VsInPinType`), `VsFind`, the Switch and function helpers,
   `VsEntryName`, copy and paste moved unchanged to `engine/include/okay/VisualScript/VsEditGraph.hpp` (`okay::vs`). The editor
   keeps its names as using-declarations, so no caller changed. One change inside: `add()` no longer asks the editor's registry
   before giving a block its starting text; the list is `VsEditGraph::StartArgs()` and a test checks that every type in it is a
   block the editor lists (it is). A program with no editor code now builds, saves, reloads and runs a graph (`vs_types`).
   Not moved: the editor's node registry (`VsDef`, `Registry()`, `FindDef`: titles, plain words, levels stay the editor's),
   `VsWireOk` (its refusal words are the editor's), `VsEstBox` (sizes of drawn blocks).
2. **One block table.** The editor's hand-written node list (titles, topics, flow exits, pin labels, text fields), the engine's
   pin-type rows and the 24 pin renames in `VisualScriptNames.hpp` are now one row per block in `engine/src/VisualScript/VsTypes.cpp`:
   `{"Branch", "Branch", CAT_FLOW, true, "True;False;", "B!:Condition;", "", 0, nullptr}` (per pin its type letter, `!` when the
   block does not work without a value there, its label). `BlockInfo`, `BlockTable()`, `FindBlock()` (an old name finds its new
   one) and `PinIndex(type, side, label)` read it; Quick blocks are in it too. The editor builds its rows from it and keeps only
   titles, plain words and levels. The logic and gameplay library generators write the new rows (the editor's generated
   `*_reg.inc` files are gone); `scripts/gen_vs_node_docs.py` reads the table and writes the same `VisualScriptNodeDocs.inc` byte
   for byte. The editor's start-up warning when the two lists disagreed is gone (there is one list) and the Target-pin warning is
   a failing check in `vs_types`. **Checked:** every row of the editor's registry (type, title, topic, flow in, exits, inputs,
   outputs, text field, hint, level; 4,276 rows with the engine-API, builtin and Quick rows) printed before and after the change is
   identical, and the pin letters of all 1,111 rows are the same as the old table's. Required flags mark only what the checker
   already required (Branch's Condition, Move Towards' object, and the text field of Play Clip, Move Towards, Load Scene, Get Var,
   Set Var). Not in the table: engine-API blocks, text-script builtins, the nine escape-hatch blocks (Get Property ...) and custom
   blocks, which keep their own single sources.
3. **Checked edits.** `VsAddChecked`, `VsLinkExecChecked`, `VsLinkDataChecked` do what `add`, `linkExec`, `linkData` do, or refuse
   and change nothing: `block.unknown`, `block.missing`, `flow.exit.missing`, `flow.input.missing`, `wire.input.missing`,
   `wire.output.missing`, `wire.type.mismatch`, `wire.loop` (a block reading its own output). Flow exits are counted by the game's
   own node built from the block's line (`VsExitCount`), as the checker counts them; function blocks' pins from their signature.
4. **`VsMergeFragment`.** Merges a piece of graph with fresh ids and returns the id map; a variable or record type the graph already
   has keeps the graph's version and is listed when the fragment's differs (paste hid this); frames and (when asked) knots come
   along. `VsPasteText` is built on it and behaves as before.
5. **Checker codes and new rules.** Every problem `ValidateGraphText` reports has a code now (29 checks got one; for example
   `block.unreached`, `event.empty`, `variable.unset`, `function.unknown`, `key.unknown`, `prefab.missing`). New warnings:
   `value.type.mismatch` (a word typed into a number or true-or-false input; the game reads it as 0 or false without a word) and
   `wire.loop` (value wires in a loop, which the game could never finish reading; found without recursion). Required inputs and
   text fields come from the table's flags, with the six blocks' own words kept (`input.required`, `field.required`). The tests
   were written first: `vs_types` with the old checker gave 10 failures (16 problems with no code, and each new rule missing).
   **Over the repository's graphs:** all 72 `.okayvs` files, the 16 + 5 recipes and the 30 templates give neither new warning
   (`vs_saved_graphs`: 7,241 checks, 0 failures). Not added: flow loops (a loop is fine when a block in it waits; the table has no "waits"
   flag yet), required inputs beyond the six blocks (flags for more blocks are a per-block decision).
6. **The rest.**
   - Hand-kept lists tested against the table: every event block has an entry name (72 of 72); the variable blocks a rename follows
     (`VsEditGraph::VarBlockScope`, which `renameVar` now uses) are all blocks except `ToggleVar`, **a dead entry found** (the toggle
     block is `Toggle`, which names a saved value); kept as a known gap the test only lets shrink. The starting texts: item 1.
   - Pure layout: auto-arrange moved to `okay/VisualScript/VsArrange.hpp`; `VsArrangeBlocks` (arrange blocks by flow, sizes from the
     caller) and `VsFrameAround` (the frame around blocks) work on a graph with no drawing. The Arrange command and Comment Around
     use them. One fix in passing: Comment Around with a selection whose blocks are all gone made a frame of nonsense size; it now
     makes the frame where the menu was opened.
   - Undo as one named step: `VsUndoBegin` / `VsUndoCommit` (frames in between commit nothing), `VsUndoName`.
   - `okay::testing::ResetProcessState()` and `LiftAllFingers()` (`PlayTest.hpp`) replace the copies in `test_vs_registry_effect`;
     `tests/vs_test_helpers.hpp` replaces the Attach / Keys / Updates copies in `test_vs_runtime`, `test_vs_templates` and
     `test_vs_recipes`. About ten other test programs still keep their own small Attach (not in the audit's list).

**Found on the way (not fixed, not part of this stage):** `tools/gen_gameplay_library.py` no longer reproduces the committed
`NodesGameplayLib.hpp` (two health actions were changed by hand in the generated file); running the generator would undo them.
Only the row output of the generator was used here.

**Tests.** 92 test programs were built and run: every `vs_*` program and every program that uses the graph model, the node table,
the checker or the Visual Script app (found by following includes and links), with `content_validators`, `build_pipeline`,
`physics_queries_ext`, `action_graph`, `visualscript`, `okay_api`, `automation`, `examples_work` and the OkayUI Visual Script app
tests. Some counts: `vs_types` 6,539 checks, `vs_names` 27,419, `vs_saved_graphs` 7,241, `vs_editor_model` 2,137, `automation`
1,135, `okay_api` 782, `examples_work` 459, `vs_templates` 381, `vs_recipes` 256, `okayui_visual_script_app` 248,
`vs_registry_effect` 237, `vs_builder` 120; all with 0 failures in the end. Failed first, and fixed: `vs_types` (the 10 failures
written on purpose before item 5, then one wrong expectation of mine: a number into a true-or-false input is allowed);
`vs_names` (228: it linted every label in the table, also the groups whose labels are not renamed yet such as "B"; it now lints
the finished groups, as the title check does); `vs_registry_effect` (1: with `ResetProcessState` between passes the save store no
longer leaks from one pass into the next, so Quick block Save Number is now proven and leaves the known-gaps list).
`engine_registry` failed on the branch's starting point for a reason outside this work (12 modeling commands missing from
`scripts/okay_registry.json`; main had already fixed it); after merging main it passes (38 checks). After the merge these were built and run again: `automation` 1,173 checks, `engine_registry` 38,
`vs_editor_model` 2,137, `vs_saved_graphs` 7,289, `vs_start` 303, `vs_types` 6,592, `okayui_visual_script_app` 555,
`okayui_visual_script_work` 67, all 0 failures; `vs_types` first failed once because main's new `Okay.World` bindings were missing
from `docs/engine_api.md` (main has the same failure); the file was rewritten from the binding table. The other 84 programs were
not run again after the merge (main's changes do not touch the files this stage changed).

### 11.4 Stage 3 as built (2026-12-09)

Built on Linux, Release, and run there. Not run on Windows; the editor, launcher and player programs were not built or opened; the
Windows golden check was not run. Changed engine and editor files were syntax-checked with g++ and MinGW. All the stage's items were
done, in the stage's order; one part of the design is changed on purpose (marked **Changed**).

**Files.** `engine/include/okay/VisualScript/Builder/OkayBuilder.hpp` (the entry: rules, setups, resolver, build, limits),
`Builder/RuleBody.hpp` (the one body language), `engine/src/VisualScript/Builder/RuleBody.cpp`, `Rules.cpp` (loader, registry, names,
part table, answers, setups), `Build.cpp` (resolver, writer, layout, records, gate), the rule files in
`engine/src/VisualScript/Builder/rules/` (`names.okayrule`, `okay.core/score.keep`, `move.keys`, `pickup.score`), compiled into the
engine as a string table by `engine/CMakeLists.txt` (the way the UI data and the renderer's shaders are; no rule folder is shipped).

1. **Rule loader.** Reads the format of 3.1 with the graphs' own tokenizer. Refuses, with the file and line: a file over 64 KB, over
   2,000 lines or with a line over 2,000 characters; an id not under the owner's prefix (`okay.core/` for built-in rules); an unknown
   block, a banned block (the escape hatches, `Fn.*`, Quick blocks); a variable block that names anything but `{slot:<capability>}`
   (with the slot's scope) or `{var:<local>}`; an event block that names anything but an event slot; a graph that moves the object
   without `claims moves:position`; a capability not in `names.okayrule`; a placeholder that names no answer (numbered ones such as
   `{0}` are refused in rules); a condition that reads no question; an unknown question kind or part; a default that does not fit
   its own question; a `!` line. The body must expand with the defaults and with every choice and yes / no answer changed on its own,
   so a mistake in an IF branch the defaults skip is still found at load. Pin labels become numbers here, once (`D add Amount ...` is
   stored as `D add 0 ...`); a label that is a different pin on the two types an IF can give a block is refused. The footprint is
   worked out here (the shared variables and events a body writes; whether it moves the object). Nothing in a file runs.
2. **One body parser; Quick blocks switched to it.** `builder::ExpandBody` reads both: the old numbered placeholders, and names,
   `IF` / `ELSE` / `END` (one level), `FN` / `ENDFN`, `REPEAT <list> AS <x>` / `ENDREPEAT` (locals numbered `_1`, `_2`; `x@prev`
   leaves the line out in the first pass; `x@first`, `x@last` after the block; at most 64 items, at most 4,000 lines made). The
   placeholder filler moved out of `QuickBlocks.hpp` into it; `qb_detail::Emit` writes the parser's lines. **One body per
   behaviour:** `QbMoveWithKeys` and `QbCollectOnTouch` lost their `body` and point at `okay.core/move.keys` and
   `okay.core/pickup.score`; their fields answer the questions of the same name (`Keys` answers `keys`). Move With Keys expands to the
   same text, byte for byte, as its old body for arrows, W A S D and both (a test keeps the old body to compare). Collect Coin On
   Touch now writes `AddSceneVar score` where it wrote `ScoreAdd`: the same scene variable (`GpScoreAdd`), so the same score.
   `vs_quick_blocks` is unchanged and passes (1,632 checks). `QbPatrol` and `QbJumpOnKey` (3.2) wait for their rules (Stage 5).
3. **Setups.** `okaybuilder 1 setup`, `use <label> <rule> [version]`, `set <label> <question> <value>`; at most 64 rules, 64 KB,
   1,000 characters an answer; `SetupText` writes one fixed order, and reading it back gives the same text.
4. **Resolver** (5, steps 1-4, 6-8; step 5, the ban list, waits for Stage 5). Providers are added for `requires ... auto` and marked
   "added for"; two providers of one capability, a missing provider, an unknown rule, a newer saved version, an unknown question, an
   answer of the wrong kind or out of range, two equal claims ("Moving this object is already used by 'Move with keys'"),
   `conflicts` lines and parts that cannot sit together are problems in plain sentences with a code. Answers are filled in plan order
   (so `default from` can read a provider), checked and normalised; a hidden question keeps its default, so it changes nothing, and
   is left out of the plan's answers. A key a body reads but its rule does not claim is a problem (`footprint.undeclared`). Order:
   providers first, then `after` / `before`, then `order`, rule id, label; never the order things were picked.
5. **Writer.** One scratch graph per section built only with the checked edits (`VsAddChecked`, `VsLinkExecChecked`,
   `VsLinkDataChecked`; a value on a pin the block does not have and an `E` line that is not the block's own entry are refused too),
   then merged with `VsMergeFragment`. Shared variables are declared once by their provider; a variable of the person's with the same
   name, type and scope is adopted (its start value kept, the record says `adopted`), another type or scope refuses the build.
   Private variables are named from their plain name, with `_2` only on a clash. Each `FN` gets a name no Function block has
   (`VsUniqueFunctionName`, moved from the editor to `VsEditGraph.hpp` for this) and `{fn:Name}` / a function slot give callers that name.
6. **Layout.** Blocks are arranged by flow (`VsArrangeBlocks`, sizes estimated from pins and exits, whole numbers), framed
   (`VsFrameAround`, the `NOTE` text, a colour from the topic), and the section's lane goes 80 units below everything in the graph,
   at its left edge. Nothing of the person's moves.
7. **Gate (4.1).** All six checks run on every build, on a copy; on any problem the person's graph is left exactly as it was: the
   game reads it; no new problem on a made block or on the whole graph (problems that were there and problems on the person's
   blocks never block); no banned block; save / load / save the same; the same build twice the same; entries in plan order.
8. **Records (6.1), written.** `#ob 1 ids <n> s <k>` (the model reads and writes it; section ids are never given twice), then per
   section `#ob section`, `#ob node <id> <section> <local> <type> live "<base text field>" "<Label=value;...>"` (a shared or private
   variable stored as `{slot:...}` / `{var:...}`), `#ob wire ... live`, `#ob frame ... <hash>`, and one `#ob var` per shared
   variable. Nothing reads them back yet except the id counters; reconciling them is Stage 4.
9. **`vs.build`** (editor automation, `editor/AutomationVs.cpp`): a graph file and setup text, optionally an object whose parts
   `object has` reads; one undo step; returns the sections, their block ids, the parts the setup needs and those the object lacks.
   Parts are never added (Stage 4 adds them with the paired undo). A setup with a problem changes nothing and says why.

**Found on the way, and fixed.**

- **The game read a Key block saved by the editor as the wrong key.** The editor's model saves a text field with a space in it as one
  quoted word (`node 2 Key "right exact"`); the game took that whole word as the key name, fell back to its first letter (`r`), and
  lost "exact". Every generated Move with keys read `down` as `d`, which the right arrow also holds. The game now reads
  `"right exact"` like `right exact` (`NodeGraph.cpp`, the Key block), as the checker already did. Hand-made graphs never had the
  word "exact" in the editor, so nothing that worked before changes.
- **The editor's load turned a made block into a Quick block.** A Switch On Or Off with only a typed value is upgraded on load to
  the Show Or Hide This Quick block (`QbConvertOldNode`); the gate's save / load / save caught it on Collect on touch's hide block.
  A block that a `#ob node` record names is now left as it is (rules never hold Quick blocks).

**Changed from the design.** The first three rules use `OnOverlapBegin` and `SetOn` (the Stage 1 names) where 3.3 wrote `OnTrigger`
and `SetActive`. Keep a score alone makes no block (only the shared variable), and the content check that players and Live Updates
use refuses a graph with no block ("the graph has no nodes"); every other generated graph passes it. Left as is: Keep a score is
always used with a rule that makes blocks.

**Tests.** `vs_builder` (332 checks, all written for this stage except the 120 of Stages 0 and 1): the built-in rules load with no
problem, topics are headings of the app's "What do you want to do?" list; the body language (IF, conditions, ten malformed bodies
each with its line, REPEAT numbering and `@prev` / `@first` / `@last`, an empty list, the 64-item limit, FN); 24 rule files the loader
must refuse, each for its stated reason, and an error hidden in a branch the defaults skip; a duplicate id refused; Move With Keys
byte for byte; Collect Coin On Touch still scores and hides; setups; the resolver (auto-added provider first, hidden questions,
parts, plan order independent of setup order, ten problem cases); eight goldens (`tests/golden/okaybuilder/*.okayvs`, text graphs:
`OKAY_UPDATE_GOLDENS=1` rewrites them), each with no checker problem, a byte-identical round trip, records, and the content check;
section ids across two builds; the person's blocks kept in place with their own problems not blocking; a refused setup and a clashing
variable changing nothing; an adopted variable; the gate refusing a build whose own On Start does nothing (REPEAT over an empty list);
FN and REPEAT through a test rule (`tests/builder/count.points.okayrule`) built twice into one graph (`AddUp`, `AddUp2`,
`counted_total`, `counted_total_2`) and run (6 and 30); and in a scene: the score starts at 5, the arrows / own keys / W A S D left
and right only move the object the right way and not otherwise, a coin gives 2 and hides, two pickups with tags A and B on one
object add 1 and 10 to one score and ignore tag C, all three together. One setup's resolve, build and gate costs about 1 ms (the seven
goldens in 6-9 ms on the shared build machine). `automation` (`vs.build`: two sections, parts and needs, a refused setup leaves the
file alone, Undo puts it back). `okayui_visual_script_app` opens four generated graphs and Frame All shows every block.
**Results.** First runs failed, and each was fixed: `vs_builder` 32 failures on its first run (the gate's save / load / save caught
the Quick-block upgrade on load; the Key block's quoted text field; my own wrong expectations: the arrow keys are fed by
`Input::KeyFromName`, not the letter `r`, a frame step is limited, so the distances were lowered, and "both" gives W A S D as the second
key), then 25, 6, 3, 0. After merging main (with Stage 2 merged as #1708), built and run again: `vs_builder` 332 checks,
`vs_quick_blocks` 1,632, `automation` 1,181, `engine_registry` 38 (after `scripts/okay_registry.json` got `vs.build`),
`okayui_visual_script_app` 575, `okayui_visual_script_work` 67, and the other 60 programs of 11.3's list (every `vs_*` program,
`content_validators`, `build_pipeline`, `physics_queries_ext`, `action_graph`, `visualscript`, `examples_work`, `templates_work`,
`okay_api`, `scripting_examples`, `save_nocode`, `scripting_density`, `inventory_script`, `module_vs_weapons`): all 0 failures except
two, which fail the same way on main and are not this stage's: `vs_categories` (91) and `vs_palette_categories` (90), every one an
`Okay.World.*` engine-API block that main's #1705 added with no palette place. `capi` was not built (not a target in this build
folder, which has the editor programs off). Not run: anything on Windows.

**Not done in Stage 3.** Scenarios are read and kept, not run (the harness is Stage 5); the ban list (step 5); the typed part table
replacing `VsAddTemplateComponents`'s word matching, and adding parts (Stage 4, with the paired undo); reading the records back
(Stage 4); `vs.build_preview`, `vs.build_rules`, `vs.build_test` (only `vs.build` was in this stage); the Windows run of the goldens.

### 11.5 Stage 4 as built (2026-12-10): regeneration, the architecture gate

Built on Linux, Release, and run there. Not run on Windows; the editor, launcher and player programs were not built or opened.
Changed engine and editor files were syntax-checked with g++ and MinGW. The items were done in the stage's order.

**Files.** `engine/src/VisualScript/Builder/Records.cpp` (records read back and written), `Regenerate.cpp` (analyze, regenerate,
remove, make it mine, release), `Parts.cpp` (the typed part table), `BuildDetail.hpp` (the writer's parts shared by the three, not part
of the interface); `Build.cpp` now makes each section as a draft; the entry `OkayBuilder.hpp` has the new calls; rules
`okay.core/game.end` and `okay.core/move.waypoints`; the test rule `tests/builder/end.on.key.okayrule`; `vs.build_section`.

1. **Analyze.** `ReadRecords` reads every `#ob` record back and reconciles it with the graph (6.1, "trust on load"): a node mark
   whose block is gone becomes `deleted` (ids are never given twice, so a missing id is the person's delete, whatever editor did it);
   a mark whose block has another type after the alias table is dropped; a type an old name loaded under is re-based to its current
   name; a generated wire whose two blocks are there but the wire is not becomes `cut`; a frame is found by its place and hash, else
   by the one frame with that hash, else by its place when only its text or only its size changed, else by the one frame with that
   text, else dropped. `WriteRecords` writes them in one order: sections in the graph's plan order, each with its section line,
   private variables, blocks, wires and frame, then the shared variables; every other comment line is kept. `Analyze` lists per
   section the person's changes (edited units, deleted, released, cut, wires of theirs on a made block, frame text or size, start
   values), the problems with its variables, and the answers that sit on a block ("changed on the block: 5", by filling each answer
   with a marker and seeing which pin it lands on).
2. **Per-unit merge** (6.3). `Regenerate(graph, section, changed answers)` resolves the graph's own setup (every section, with the
   target's answers changed), makes a fresh draft of the section in a scratch graph with the names the graph uses now (shared
   variables by capability, private variables and functions by their records), and compares MINE / BASE / NEW per unit: a block's
   type, its text field, each typed value, each generated wire, each start value, the frame's text and size. Mine = base takes new;
   new = base keeps mine; both the same is kept; both different asks, and no answer keeps mine ("Use new" through `choices`). Ids are
   kept when section, local and type match. After it, the stored base is the new generation, so a kept hand value is still a hand
   value next time.
3. **Tombstones.** A deleted local is never made again, whatever the answers or rule version, until "Bring back" (`bringBack`); a
   local the rule newly makes has no record, so it is made. A new block that only a deleted or cut block would run is skipped with a
   row ("would have nothing to run it"), and `source:<local>` = `restore` brings back what ran it.
4. **Wire scan.** Before a block is removed (the rule no longer makes it) or replaced (the rule now makes another type there), every
   wire on all four sides is looked at: one that is not the section's own generated wire is the person's, and the block is kept and
   released ("not made by the rule any more, but you changed it; it stays, as yours"). A type change on a touched block is a
   both-changed unit: Keep mine keeps the old block, released; Use new replaces it and lists each wire of the person's that goes. A
   value input the person already feeds is not taken over silently (ask; Keep mine leaves the rule's wire unmade and records it cut).
   Generated wires merge as sets by local names; a released block of another type keeps the rule's wires by pin label or they are
   listed as "will not be connected".
5. **Variables by slot.** A shared variable is found by its capability through its `var` record. `renameVar` now updates that record
   in the same call, so a rename is not an edit of every block; a rename by an editor that keeps but does not maintain the records is
   found again through the blocks that name it. A type or scope changed by hand, or a variable deleted, is a problem
   (`var.changed`, `var.missing`) and nothing is rebuilt over it. Start values are three-way units; an adopted variable's start value
   is never written. A build into a graph that already has sections resolves them too: a provider in the graph is used, not added
   again (one score for a coin added later), its users' list grows, and a second provider of the same capability is refused.
6. **Frames.** Text and size are units. The frame only grows by itself, to hold new blocks, and only when its size is still the
   generated one; a resized frame keeps its size and the record keeps the generated size as the base.
7. **Parts with a paired undo** (7.4). One typed part table (`Parts.cpp`: per part, how it shows on an object and how it is added,
   in the recipes' old order) replaces the word matching in `VsAddTemplateComponents`, which now reads it; the rule loader and the
   resolver read its names. `vs.build` and `vs.build_section` with an object add the parts it lacks inside the same automation
   command, which is one editor undo step with the graph file: Undo takes both back and the object is exactly as it was. Nothing
   removes a part except that Undo or the person.
8. **Layout after regeneration** (7.1). New blocks go where a fresh layout puts them relative to the section's frame (or a kept block
   of it), moved right in steps, then below the section, while they overlap a block or another frame; existing blocks never move. If
   the frame grows down, everything below its old bottom moves down by the same amount, as a whole ("N blocks and frames below will
   move down"). On every write the made blocks of all sections are put in plan order on the places they hold in the block list (the
   person's blocks keep theirs), and a section's flow wires on one exit come before the person's.
9. **Rules 4 and 7.** `okay.core/game.end` provides `game.end`, a graph function `EndGame(result: Text)` that remembers the result in
   the shared scene variable `game_result` and then pauses (`PauseGame`) or starts the scene again (`RestartScene`); `test/end.on.key`
   calls it from a key with `CallFunction {slot:game.end}`, so the gate runs with a shared function and a second section calling it.
   `okay.core/move.waypoints` makes one Follow Path block per point through REPEAT, chained by their Done exits from one Every Frame.
   **Changed from the design (10.4):** "stop time or load a scene" became "pause or start the scene again": `SetTimeScale` and
   `LoadScene` are in the family of names decision 2 renames before a rule file holds them, and `PauseGame` and `RestartScene` are our
   own words already.
10. **Other editor actions (6.4).** Collapse to Function releases the made blocks it moves (`ReleaseBlocks`); the other rows need no
    code of their own, because the records reconcile against the graph: a move is not a unit; a delete (with or without its
    neighbours rejoined) leaves a missing id, a tombstone; a copy gets new ids with no record; a block put on a generated wire leaves
    that wire missing, so it is cut, and the two new wires have no record; a quick fix changes a unit like any hand edit; an old name
    re-bases on load.
11. **`vs.build_section`** (editor automation): `list` (sections, answers, the person's changes, answers on blocks, dropped marks),
    `preview` (the rows; nothing changes), `change` (new answers), `rebuild`, `remove`, `mine`, `release`; `choices` and `bring_back`
    as in 2 and 3; with an object, the parts the section now needs are added in the same undo step. One undo step.

**Changed from the design, or made more exact while building** (each found by a failing test first):

- **The gate knows a made block's problem by its section and local name**, not its id (4.1 item 2): a block rebuilt as another type
  has a new id, and the problem its predecessor had (an event whose wire the person cut does nothing, before and after) is not new.
- **"A new block whose source is gone" is decided on the merged graph**: a new block that no event, function or running chain reaches
  after the merge is not made (one step back, as 6.3 sketched, missed a source that is itself cut off by a deletion).
- **A wire the rule no longer makes stays when one of its blocks is the person's now** (released), as theirs; removing it left what
  they kept cut off.
- **A frame is also found at its place in the list when it still sits where it was made**, so changing both its text and its size is
  two kept units, not a dropped frame. A frame changed in text, size and position at once counts as the person's.
- **The frame grows only to hold new blocks**, not because the person moved blocks out of it.
- **All made blocks (not only events) are kept in plan order** in the block list on every write; that is what makes "in place equals
  fresh" hold for the block order.
- **Make it mine is refused for a section other sections need** (it provides their shared variable or function); its private
  variables simply lose their records (a later section's private variables are named so they never clash, so nothing can adopt them).
- Rule 4's ending is pause or restart (item 9 above).

**Tests** (`tests/test_vs_builder.cpp`, `TestStage4`; 250 checks of the 582, the rest Stages 0 to 3). Ten setups cover every built-in rule
and the FN + REPEAT test rule. Each property of 6.5 is a counted property over generated cases:

| Property (6.5) | Cases | Held |
|---|---|---|
| Rebuilding with the same answers changes nothing: every section of every setup; after save and reload; and from a file of the old block names (the alias upgrade path), which rebuilds to the fresh text exactly | 42 | 42 |
| A seeded hand edit, then one changed answer, is still there: every edit (change a value on each made block, delete each made block, with and without its neighbours rejoined, cut each generated wire, drop a loose block of the person's below the sections, wire a block of theirs to every made output and every made flow input, move every made block, rename the shared variable) times every other answer of every shown question; every result passed the gate | 1,430 | 1,430 |
| No block of the person's loses a wire without a preview row (the same cases) | 1,385 | 1,385 |
| The same, with "Use new" on every both-changed unit | 45 | 45 |
| Delete or release one made block, save, reload, rebuild twice: the block count does not change (every made block of every setup) | 194 | 194 |
| Layout after a rebuild (7.1): no two blocks overlap by the estimate, every made block is inside its frame, no frame overlaps another frame or a block of the person's | 1,340 | 1,340 |
| Deep tier: 40 random histories of 8 steps (add a section, remove one, change one answer) on the five built-in rules; for the 35 that end with sections, the made blocks, their values and their wires in place equal a fresh build of the same sections, in the same block order, and the layout holds | 70 | 70 |
| Undo returns the exact earlier text (one change between `VsUndoBegin` / `VsUndoCommit`; Redo gives the result again) | 1 | 1 |

Each row of 6.4 has its own test on the coin: a move is not an edit; a rename keeps the record (also a rename the records did not
follow); a type, scope or deleted variable refuses the rebuild and changes nothing; a delete with its neighbours rejoined is a tombstone
and the rejoining wire stays, Bring back makes it again, and a deleted block stays deleted when the answers change; a copy has no records; a block
put on a generated wire leaves it cut and keeps the person's two wires; Collapse to Function releases what it moved and a rebuild makes
nothing twice; the checker's quick fix (plugging in an unreached block) is the person's change and survives; the frame's text and size
are kept, its text as a both-changed unit. Also: Remove (refused while others need the section; edited blocks and a variable still in use
stay), Make it mine, a later section using the graph's own score, answers read back, the part table, rules 4 and 7 in a scene (the key
ends the game with "won"; the object reaches the last point), two providers of `game.end` and Go between points with Move with keys
refused. Two new goldens: `game_end`, `waypoints`; the seven of Stage 3 are unchanged. The seeded cases take about 2.6 s, the deep tier
about 0.2 s (shared build machine, Release).

`automation`: `vs.build` with an object adds Audio and Trigger, Undo gives the object back exactly as it was (its saved form compared)
and the file, Redo both; `vs.build_section` lists the hand edit, a preview asks about it and changes nothing, a change keeps it (7) and
drops the sound, Undo puts the file back; an unknown section is refused. `okayui_visual_script_app` opens a hand-edited generated graph
and the same graph rebuilt with new answers; Frame All shows every block of both.

**Results.** The first run of the new tests: 9 failures (a call of a function another section provides was refused a value, because the
scratch graph did not know the function; a released block lost the generated wire to the block after it; the gate counted a rebuilt
event's old problem as new; a new block that only a deleted event would run was made; a frame changed in text and size was dropped; the
part words came back in text order), then 8 and 5 (a call to a function the person deleted; the frame grew around moved blocks and pushed
the next section down; a call's block was sized without its pins, so it stuck out of its frame by the estimate; two mistakes of mine in
the test: a dangling pointer and the order a message was built in), then 0. `dup_lint` found four copies (a string splitter, two pieces
of `vs.build`, the app test's open-and-show), all replaced by one shared helper each. Built and run, all after merging main (Stage 3
squashed as #1711): `vs_builder` 582 checks, `vs_quick_blocks` 1,632, `automation` 1,200, `engine_registry` 38 (after
`scripts/okay_registry.json` got `vs.build_section`; it failed first, as expected), `vs_categories` 46,441, `vs_palette_categories` 26,874,
`okayui_visual_script_app` 588, `okayui_visual_script_work` 67, and 63 more: every other `vs_*` program, `content_validators`,
`build_pipeline`, `physics_queries_ext`, `action_graph`, `visualscript`, `examples_work`, `templates_work`, `okay_api`,
`scripting_examples`, `save_nocode`, `scripting_density`, `inventory_script`, `module_vs_weapons`: all 0 failures.

**Is the gate reliable?** On Linux, for everything tested: yes. Every property of 6.5 held in every generated case and every row of 6.4
has a passing test, so work on rules can go on (Stage 5). What it rests on, and its limits: ids are never given twice (a missing id is the
person's delete); a record that does not reconcile is dropped and the thing becomes the person's, never the reverse; a regeneration that
would leave a new problem on a made block is refused as a whole and says why, so the worst outcome of an unforeseen case is "nothing
changed", not a damaged graph. Not proven: combinations of two hand edits at once (each was seeded alone), rule versions (all five rules are
version 1; a newer version goes through the same code as changed answers), packs, and anything on Windows. The deep tier ran 40 histories,
not the nightly thousands of Stage 5.

**Not done in Stage 4.** The page (Stage 6), so no "asks first" before Collapse to Function releases owned blocks, and the Visual Script
app's own Apply with the paired scene step (only the automation commands pair them now); a setup saved from a graph with kept hand edits
does not list them yet; `vs.build_rules`, `vs.build_test`; the Windows run of the goldens; the score gap of 11.2 (still two scores).

### 11.6 Stage 6 as built (2026-12-10): the page, with the overlap removed

Built on Linux, Release, and run there, before Stage 5 (the owner wanted to see OkayBuilder first; nothing here needs Stage 5). Not run
on Windows; the editor and the Visual Script program were not built or opened: everything below was driven through the app's own
drawing in the headless app test. It stays unverified until it is seen running in the editor on Windows. Changed engine, app and editor
files were syntax-checked with g++ and MinGW.

**Files.** `engine/src/VisualScript/Builder/Session.cpp` (the page's session, words for the page, saved setups; declared in the entry
`OkayBuilder.hpp`), `shared/VisualScriptAppBuilder.cpp` (the page), small changes in `shared/VisualScriptApp.cpp` / `.hpp` /
`VisualScriptAppImpl.hpp` / `VisualScriptAppAids.cpp` / `VisualScriptAppCanvas.cpp` (the menu item, the start screen's button, Undo and
Redo through the page's pairing, the frame colours as one helper), `editor/VisualScriptAppHost.cpp` (`startPlay`), and for item 3
`editor/VisualScriptRecipes.hpp`, `VisualScriptTemplates.hpp`, `VsEditorActions.hpp`, `AutomationVs.cpp`.

1. **The session (7.2) is the engine's.** `builder::Session` holds the picks as setup lines (labels from the rule id, `pickup_score`,
   `pickup_score_2`); `Cards` resolves the graph's own sections plus the picks and gives per pick the questions shown now (a question
   whose `when` is false is hidden and keeps its default), every answer, the resolver's problems about that card in the rule's own
   sentence, and "also adds" (the providers added for it). `Preview` builds a scratch copy with `BuildSetup` and words the result:
   "Adds "Collect on touch" (2, Only things with a tag, Gem, yes): 4 blocks in one frame", the blocks by title, "Also adds "Keep a
   score", which "Collect on touch" needs", "Uses the "Keep a score" this script already has (not made twice)", "Adds the saved value
   score (Number, shared by the whole scene, starts at 0)", "Nothing already in this script is moved or changed", "The object that runs it
   needs: Audio, Trigger". `Apply` is `BuildSetup` on the graph, so a preview and its Apply give the same text (tested). No logic is in
   the page; `vs.build` and `vs.build_section` are the same calls headless.
2. **The page** (Graph > Build it for me..., and a "Build it for me" button on the empty-graph start screen beside Start empty). One box
   over the canvas with four steps: *What it should do* (every rule but test rules, under the app's "What do you want to do?" headings,
   a tick box and its sentence; saved setups below), *Questions* (one card per pick, each shown question with the app's widget for its
   kind: the key field for Key, a list for Choice, a tick box for yes / no, a text box for numbers, tags, names and lists of points;
   "Take out"; problems in red beside the card), *Look before you build* (the result drawn small and read-only from the scratch graph,
   frames and blocks with their titles, the new blocks outlined, beside the change list; under it in a narrow window), and *In this
   script* (Check and Play, then a row per built part: its answers in words, its blocks, how many of them the person changed; Change
   answers, Rebuild, Remove, Make it mine, Make selected blocks mine). Its sizes follow the UI scale; tested at 1280 x 800, 640 x 720
   and 1280 x 800 at 150%, every button inside the window.
3. **Apply is one undo step, with the parts (7.4).** The page's Apply, Change answers, Rebuild, Remove, Make it mine and Make selected
   blocks mine each run between `VsUndoBegin` and `VsUndoCommit` (the editor's name-to-reference upgrade of a shown graph is run inside
   the step, so it is not a second step). With the editor and a selected object, the parts it lacks are added after the step and
   recorded on it: Undo of that step removes exactly the components it added (by pointer, only if still on the object), Redo adds them
   again. Tested: apply, undo: the graph's text and the object's component list are exactly as before; redo: both again.
4. **Change answers** goes back to the questions with the section's answers, the preview is `Regenerate(..., apply = false)` on a
   scratch copy with its rows, Apply is `Regenerate`. Rebuild, Remove (`RemoveSection`), Make it mine (`MakeSectionMine`), Make
   selected blocks mine (`ReleaseBlocks` on the selected blocks of that part) are the Stage 4 calls; a refusal (removing the score the
   coin needs, making it mine while others use it, nothing selected) says why and changes nothing.
5. **Check and Play (7.6).** Check is the checker's problems as the Problems panel words them (`problemLines`, now one function for the
   page and `ProblemLines`). Play attaches the graph to the selected object (Attach to Selected Object, which saves it) and calls the new
   host hook `Config::startPlay`, which the editor sets to its Play. The Visual Script program has no game: the page says playing needs
   the editor.
6. **Saved setups (7.5).** `okaybuilder 1 setup` files in `<project>/Assets/Builder/setups/<name>.okayrule` (`SetupFolder`,
   `SavedSetups`, `SaveSetup`, `ReadSetup`): the picks, or with nothing picked the script's own parts (`GraphSetupText`, built again into
   an empty graph it gives the same text). Names are letters, digits, spaces, - and _ (at most 60), so a name cannot leave the folder; a
   file that is not a setup is not listed; loading checks the text with `ParseSetup` and a bad file changes nothing. **Not done:** the
   per-user folder (only the project's), and listing setups of packs.
7. **The overlap removed (item 3).** The behaviours a built rule fully covers now point at their rules, and their old entries are
   deleted: the recipes **Move with arrow keys** (was a Quick block; now `okay.core/move.keys`, arrows, 5) and **Collect coins and
   score** (was a Quick block; now `okay.core/pickup.score`, 1 point, sound), and the templates **Move with WASD** (was `tpl::MoveWasd`,
   deleted; now `move.keys` with W A S D and the arrows, 5) and **Pickup** (was `tpl::Pickup`, deleted; now `pickup.score` without
   sound). A recipe or template keeps its name, sentence and parts and gets `setup`; its `graph` is what the rule makes in an empty graph
   (`VsRuleGraph`), computed, never kept. Putting such a recipe on a graph builds the rule there (`VsPlaceRecipe`: below what is there,
   framed, with its records, so the page can change its answers later); the start cards, Pick a Recipe and `vs.add_recipe` use it; a
   template replaces the graph with the rule's text as before. **Same result, tested** (`vs_recipes`): the converted Move with arrow keys
   and the old Quick block move the object to the same place for right, left, up, down, right with up, D and no key; the converted coin
   and the old Quick block give the same score and both hide. The templates' tests: W A S D and the arrows move it; the coin adds 1 to the
   scene's score and hides.
   **Not converted, because no built rule covers them:** Jump with Space and the Jump template (no jump rule yet, 10.8), Guard walks back
   and forth, Patrol and Moving platform (Go between points stops at the last point; they turn back for ever), Win at score, Win or lose,
   Health, Game over when health is 0 (goal.score and health.hurt are not built), and the More recipes' "Collect coins and score" (an
   On Start that adds a point plus a Collect block on the tag coin: a different behaviour under the same name).
   **What changes for a person** (accepted limit 14, owner decision 3's default): these four now give several real blocks in a frame
   instead of one Quick block or a hand-made graph; the Move with WASD template no longer prints "Ready. Move with W A S D." on start and
   no longer has a `speed` variable in the Inspector (the speed is on its Multiply blocks, and Change answers sets it); the Pickup
   template keeps no object variable `score` or `points` (the score is the scene's `score`, which the template's sentence already called
   "also a scene variable"). Quick blocks stay in the Add Block list.

**Changed from the design, or made more exact while building.**

- **The preview is its own small drawing, not the canvas's drawing split out** (7.3 said "a drawing function split out of drawCanvas").
  Splitting `drawCanvas` (1,300 lines with input, plugs and live values) for a picture was a large change for a small gain; the sketch
  draws frames, blocks with their titles and the wires from the same estimated sizes the layout uses. A full read-only canvas can follow.
- **The page is a box over the canvas,** like Pick a Recipe and Templates, not a page in their place: those two stay (Stage 7 turns the
  rest into rules) and the page is reached from the Graph menu and the start screen.
- **Problems beside the card have no one-click fix yet** (7.2 "with a one-click fix where one exists").
- **The parts are paired by the app, not through the editor's scene undo** (7.4 "a host hook that adds the parts through the editor's
  scene undo"): the app removes and re-adds exactly the components of its own step. The editor's own scene Undo (in the Scene window)
  does not know about them; Undo in the Visual Script window does. The automation commands keep their pairing through the editor's undo.
- **"If Apply would turn a solid object into a trigger, the page says so"**: the part table never turns a solid box into a trigger (it
  adds no second box), so the page says instead that the object is solid and a touch zone needs its box changed first.

**Tests.** `vs_builder` TestStage6 (76 checks of 658): the page's rule list (built-in only, topic order), labels, cards (shown and hidden
questions, defaults, also adds, a wrong answer on its own card), setup text round trip and a bad text changing nothing, preview rows word
for word, the preview not touching the graph and equal to Apply, a second coin using the graph's score, a refused setup changing nothing,
`GraphSetupText` rebuilding the same script, saved setups (names refused, overwrite, a rule file not listed, read back). The app test
(`okayui_visual_script_app`, 918 checks, about 110 new per size times three sizes and the program): the whole flow above through the
start screen's button, the tick boxes, the page's buttons and its hooks, at three sizes, with every step's field on screen; the program
without an editor. `vs_recipes` and `vs_templates`: item 7.

**Results.** Failed first, and fixed: `vs_builder` 1 (the "uses the score this script already has" row was looked for in the plan that
includes the graph's own sections, where the score is not "added"; it is now looked for in the picks' own plan); the app test 129, then
18, then 0: the Details pane emptied the list of drawn fields every frame, so the page's and the start button's places were lost (the
page's now stay); the editor's name-to-reference upgrade of a shown graph made a second undo step after Apply (now inside the step); in a
640 px window the start screen's stacked buttons were pushed up over the cards and the click landed on a card (the cards now leave room
for the extra row); at 150% Check and Play were below the part rows, out of view (now first). Looking at the pictures found two more:
the preview's blocks had no words at small sizes (now at least 8 px, cut to the block), and a wrong typed answer was replaced by the
default in its box, so emptying a box to type a new number undid itself (a typed answer now stays, with its problem beside it; tested).
`vs_easy_ops` 1: a test pasted the coin recipe's text as plain blocks and expected it to load back the same; with no records, the editor's
load turns the hide block into the Show Or Hide Quick block (11.4's known upgrade, harmless here: same behaviour); the recipe is now put
on a graph through its rule (`VsPlaceRecipe`), as the app does, and that round-trips. `dup_lint`: one copy (the app test's
count of blocks on screen), now one helper.
Built and run after merging main (Stage 4 squashed as #1713): `okayui_visual_script_app` 918, `vs_builder` 658, `vs_recipes` 257,
`vs_templates` 383, `automation` 1,200, `engine_registry` 38, `vs_saved_graphs` 7,663, `vs_quick_blocks` 1,632, `vs_start` 535,
`vs_easy_ops` 70, `okayui_visual_script_work` 67, `vs_types` 6,592: all 0 failures. Before the merge, on this branch, also the other 59
programs of 11.5's list (every other `vs_*` program, `action_graph`, `build_pipeline`, `content_validators`, `examples_work`,
`inventory_script`, `module_vs_weapons`, `okay_api`, `physics_queries_ext`, `save_nocode`, `scripting_density`, `scripting_examples`,
`templates_work`, `visualscript`): all 0 failures; they were not run again after the merge (main's changes since were OkayScript and the
squashed Stage 4). No golden picture changed (the start screen's button is not in any golden). Not run: anything on Windows.

**Pictures** (never in the repository; `OKAY_SHOT_DIR`, in the session's scratch folder `okb6/shots/`): each step at the three sizes,
`okb6_<size>_<step>.png`: 0 the start screen with its button, 1 picking, 2 the questions (and with a wrong answer), 3 the preview,
4 In this script after Apply, 5 the built script on the canvas, 6 the preview of changed answers, 7 the rows after it, 8 saved setups,
9 Check and Play.

**Not done in Stage 6.** Stage 5 (mass testing) as a whole; the per-user setups folder; one-click fixes beside a card; a full read-only
canvas for the preview; the editor's scene Undo knowing about the added parts; `vs.build_rules`, `vs.build_test`, `vs.build_preview`;
asking first before Collapse to Function releases made blocks; anything on Windows or in the real editor window.

## 12. Accepted limits

1. Only Stages 0 to 4 and 6 were built and run, on Linux (11.1 to 11.6); the page was driven headless, never in a real window. Still unverified: open claims on #422, most pin labels beyond the
   worked example, anything on Windows. Action List score and scene score are two scores (11.2), not joined.
2. A lot of groundwork lands before the owner can try anything. Stages 1 and 2 touch a 3,910-line header used by about 30 files
   and 60 tests. The page arrives at Stage 6.
3. A test build from before Stage 1 strips the marks when it saves a generated graph. The result is safe (everything becomes
   hand-made; OkayBuilder only adds) but "Change answers" is lost for that file, and the old build gives no warning.
4. Someone who edits the file by hand in a text editor can confuse the marks. The load checks drop marks that do not fit; they
   cannot catch every case.
5. A switched-off combination reaches users with the next test build, not instantly. Taking in the ban lines is one command, but a
   session has to run it.
6. Repair is not automatic. The system finds, shrinks, classifies, records and bans; a person or agent fixes the rule. The 14-day
   limit is a brake, not a cure.
7. Pairs of interacting rules are fully covered; triples and deeper only by nightly sampling. A failure that needs three specific
   rules can reach a test build first. Untested built-in combinations are allowed if they pass the resolver and the gate; the
   other choice would grey out most of the page.
8. "Not provable together" pairs are allowed with no behaviour proof in combination. The page does not warn about them.
9. Each section has its own event blocks, so six behaviours give several "Every frame" blocks. That keeps every section removable
   alone, which wins over tidiness by default (owner decision 4). It is equal in function to a hand-made graph but not as tidy.
10. The rule body is a small language. One-level `IF`, `FN` and `REPEAT` cover the first areas. State machines and inventories with
    lists will often need a new high-level block (ordinary Visual Scripting work, usable by hand too) rather than a clever rule.
11. Capabilities and claims are a hand-kept vocabulary. The computed footprint catches shared variables, events, keys and parts.
    Fights through timing or physics are found only by tests, and only if a check notices.
12. Checks are relative and loose on purpose. Passing proves no rule's stated promise broke, not that the game is what the user
    meant. The mutation tier limits how loose.
13. Layout is proven on estimated block sizes. Wide titles may sit close until the estimate is improved. No wire-crossing reduction.
14. Converting the recipes and templates changes what beginners get: several real blocks instead of one Quick block. This follows
    the owner's request but is visible.
15. Rules are limited to blocks that exist. Vehicles, building and multiplayer will be thin at first. There are no sub-graphs.
16. Values are re-read with no caching (`NodeGraph.cpp:66-113`). Measured in Stage 0 up to 72 blocks only (0.27 to 0.35 ms for 60
    frames, 11.1); larger generated graphs are unmeasured.
17. Headless tests cannot prove real window input or network delivery.

## 13. Decisions that are the owner's, with the safe default taken

1. **The on-screen label.** Default: "Build it for me". ("Builder" alone sits near Build mode and the Build window.)
2. **Block names under rule 19g.** The first rules use about 20 block types, among them `OnTrigger`, `OnUpdate`, `SetActive`,
   `SetTimeScale`, `LoadScene`, `OnDeath`, which are in the family `docs/scripting/okay_api.md:19-20` lists as copying another
   engine. Default: rename them to our own names (following the OkayEngine API's own hook words) with aliases, in Stage 1, before
   any rule file, stored case or mark holds them. The alternative is the owner's explicit "keep".
3. **Recipe cards will make several real blocks** instead of one Quick block. Default: yes; Quick blocks stay in the Add Block list.
4. **Tidy or removable.** Default: each section keeps its own start blocks. Sharing one "Every frame" block is offered later.
5. **Dead Actions code** (`DrawSimpleRules`, `VsCodeToHandlers`). Default: delete.
6. **The model move goes first** as its own change. Default: yes.
7. **Packs with code.** Default: data-only packs first; code needs a per-project allow.
8. **How rule packs are shared and signed.** No default; waits for the owner (rules 18, 19b).

## 14. Flaws found in review, and where each is answered

| Flaw | Answer |
|---|---|
| The gate demanded zero problems on the whole graph | Gate by difference on owned blocks, 4.1 |
| Deleted and released blocks were made again | Tombstones per local, 6.1, 6.3 |
| Wire ownership contradicted itself | One mark per generated wire, sets merge, 6.3 |
| Hand wires on the far side of a block were not seen | Four-direction scan before any removal, 6.3 |
| Renaming a shared variable split the state | Slots keyed by capability, 6.1, 6.3, 6.4 |
| Section ids could be reused | High-water mark in the file; setups get fresh ids, 5, 6.1 |
| The frame mark pointed at a list position | Hash and base values; unreconciled marks dropped; frames merge three-way, 6.1, 6.4 |
| Hashes over values that save and load rewrite | Canonical form, one number routine, reload property, 6.1, 6.5 |
| Output depended on history | Canonical placement on every write, byte-exact property, 4, 6.5 |
| Undo did not cover parts | Paired scene step and derived rows, 7.4 |
| Regeneration ran blocks into other sections | Collision check and whole-lane shifts, 7.1 |
| Setup and graph drifted after Keep mine | Base values stored; answers read back, 6.3 |
| The rule body was a second syntax and a second copy of Quick blocks | One grammar, one body per behaviour, Stage 3, 3.2 |
| A user deletion and a rule addition could not be told apart | A mark per local whether or not the block exists, 6.1 |
| Scenario checks could not hold in combination | Relative checks, `self`, answers in scenarios, paper proof, 3.3, 3.4 |
| Functions and general logic had no proven route | `FN` and `REPEAT` in Stage 3; rules 4 and 7 before the gate, 10, 11 |
| New line kinds broke released players | `#ob` comment lines, stripped on export, 6.1 |
| Editor actions made blocks look hand-edited | Mutator table with tests, 6.4 |
| Block names copy another engine | Owner decision 2, default rename before rules, 13 |
| Disabling was not automatic and nightly turned main red | Artifact, issue comment, one-command intake; new failures not red, 9.5 |
| Contextual questions were weak | Conditions over capabilities, other cards and the object, 3.1 |
| Run order rested on file order alone | Canonical order, gate check, reversed-order scenario, 4, 4.1 |
| Pieces assumed that do not exist | Phone reader read (no parser of its own); rules compiled in; Stage 0 tests; block table before "checked", 3, 11 |
| One name, one home stretched | One home, one file family, page ships with the overlap removed, 1, 11 |
| "Identical to hand-made" met loosely | Plain variable names; tidy-or-removable stated as an owner choice, 3.1, 13 |
| Packs made "no code on load" untrue | Data-only first, "contains code" allow, open security item, 8.1 |
| The scenario union could not tell wrong from right | Difference runs, uses / disturbs, "not provable together", 9.2 |
| Nothing proved a scenario can fail | Mutation tier, every answer matters, 9.3 |
| The fast tier had no bound | Interaction pairs, 120-second sample, shards, coverage line, 9.4 |
| State leaked between runs | `ResetProcessState`, per-case fingerprint, `leak.*` codes, 9.6 |
| Timing and physics scenarios would be flaky | `until`, real touch, tolerances, flake gate, 3.4, 9.3 |
| Bans and claims went stale | Versions on ban lines, auto-removal, 14-day limit, claims re-proven, 9.5 |
| Packs could break built-in rules | Computed footprint, forced prefixes, own-rule-only bans, local re-tests, 5, 8.1 |
| Shrinker and codes misattributed | Failure identity, plan-level shrink, grouping, core failures, 9.5 |
| Failures were lost in CI | Artifact, full text in the summary, seed, issue comment, 9.4, 9.5 |
| Determinism tested on one machine; no compatibility test | Goldens on Linux and Windows, version corpus, stripped-marks case, 9.7 |
| Export and sanitizers were outside the loop | Export ratchet, generated export cases, sanitizer slice, loader fuzz, 9.1, 9.7 |

## 15. Written from

This project's own formats and code (the `.okayvs` format, the Quick-block body language, the regeneration idea already used for
models in `engine/include/okay/Modeling/Guided.hpp`), and general published ideas: covering every pair of option values, shrinking a
failing input one part at a time, three-way comparison, and checking tests by making small wrong versions of the thing under test.
No outside code, names or testing library.

## Possible IP conflicts

One item, flagged, not new code: the block names listed in owner decision 2 may copy another engine's script API (rule 19g). The
six the first three rules use were renamed in Stage 1 to the OkayEngine API's own words (11.2); the rest are renamed with the rules
that first use them, before a rule file holds them. Otherwise none found.
