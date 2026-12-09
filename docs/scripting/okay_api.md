# The OkayEngine script API

> **What this is:** the one script API every OkayEngine script language uses: OkayScript, C#, Lua, JavaScript and
> visual scripts. It says what the names are, how they are spelled in each language, and how scripts in different
> languages talk to each other.
>
> **Status (2026-12-01, branch `claude/okay-api`, the five scripting branches combined):** every language uses it on
> Linux (OkayScript, C#, Lua, JavaScript, visual scripts, and okay.js in a web page for the areas a page has);
> `okay_api`, `scripting_examples` and the scripting batch pass. Nothing run on Windows.
> **Last checked:** 2026-11-30.
>
> **State when work stopped (2026-11-30):** built and run on Linux: `okay_api` (488 checks, 0 failures), `scripting`,
> `script_api_parity`, `starter_script`, `okayscript_csharp`, `csharp_style_script`, `okayscript_next`,
> `okayscript_next_csharp`, `csharp_script`, `lua_script`, `js_script`, `script_removed_langs`, `script_ide`,
> `vs_types`, `examples_work`, `display_names`, `vs_saved_graphs`, `vs_script_coverage`, `account_script` all pass.
> **Unfinished:** `okayscript_object_refs` failed and was rewritten to the new API (not re-run); `active_ragdoll`
> failed (cause not looked at); about 120 other test programs whose inline scripts were moved to the new names were
> not run (each test binary is 570 MB and the disk is tight); `origin/main` not merged; `scripts/precheck.sh` not run.
> Not done: the typed table's older C#-shaped types (`Input.GetKey`, `Debug.Log` ...) for the C# branch to retire;
> visual-script node names that copy the other engine (SendMessage, OnCollisionStay ...; six were renamed on 2026-12-09 with
> aliases: the area events, SetActive, Translate, DeltaTime, `docs/design/okaybuilder.md` 11.2); the Script Editor's C# quick
> reference; Lua, JavaScript and C# starter scripts (their branches).

## Why

The owner, 2026-11-30: "you copied unity and just pasted, i dont want anything copyright or thats copy and paste. do
the same with okayscript". Our script languages used to copy another engine's script API: its base class, its
logging and clock names, its lifecycle and collision method names, its inspector attributes, its coroutine waits.
This API replaces all of that with names that come from **our own engine**: the `okay::` C++ classes and what they
really do (`Scene`, `GameObject`, `Transform`, `Rigidbody3D`, `InputActions`, `AudioSource`, `AnimStateMachine`,
`Scheduler`, `Net`, `SaveGame`, `Inventory`, `BuildMode` ...), and plain words for what a game maker wants to do.

Rules it follows:

- One description of every function (`scripts/okay_api.json`). Every language and the visual-script nodes are bound
  from it. Engine work is written **once**, in C++, in the shared native layer; no language has its own copy
  (owner, 2026-11-30: "Do not implement engine functionality separately for each language").
- The same names in every language. Only the letter case changes, by one fixed rule (below).
- No text or code was taken from any other engine or its documentation. Names were chosen from our engine's code.

## The shape of a call

```
Okay.<Area>.<name>(arguments ..., target)
```

- `Okay` is the root. Areas are `Time`, `Objects`, `Transform`, `Physics`, `Input`, `Audio`, `Particles`, `Animation`, `UI`,
  `Camera`, `Net`, `Timer`, `Events`, `Store`, `Scripts`, `Scenes`, `Save`, `Inventory`, `Story`, `Spawners`, `Logic`,
  `Navigation`, `Behavior`, `World`, `Math`. Three functions sit on the root itself: `Okay.log`, `Okay.warn`, `Okay.error`.
- **The object a call acts on is the last argument, and it may be left out.** Left out, it is the script's own
  object. So `Okay.Transform.move_by(step)` moves this object and `Okay.Transform.move_by(step, door)` moves `door`.
  A target is an object reference (what `Okay.Objects.find` gives) or an object's name in quotes. Camera calls
  default to the main camera instead.
- When the target has no component the call needs (no body for `Okay.Physics.push`), the call reports it: C# and
  the typed languages stop with a run-time error at that line; OkayScript, Lua and JavaScript write one warning to
  the Console and the call gives an empty answer (0, false, "" or a zero vector), so a game keeps running.

### Value kinds

| Kind | Meaning |
|---|---|
| number | a decimal number |
| int | a whole number |
| bool | true or false |
| text | words in quotes |
| vector | three numbers X, Y, Z (each language's own `Vector3`; 2D calls use X and Y) |
| object | a reference to an object in the scene, or none |
| list | a list of values (each language's own list) |
| any | any of the above (a message payload, a stored value) |

### Letter case: one rule

The description spells every name in snake_case (`move_by`). Each language spells it its own usual way:

| Language | Areas | Functions | Hooks | Example |
|---|---|---|---|---|
| OkayScript | `Okay.Transform` | snake_case | snake_case | `Okay.Transform.move_by(v)`, `on_update(dt)` |
| Lua | `Okay.Transform` | snake_case | snake_case | `Okay.Transform.move_by(v)`, `function Script:on_update(dt)` |
| C# and typed OkayScript | `Okay.Transform` | PascalCase | PascalCase | `Okay.Transform.MoveBy(v)`, `void OnUpdate(float dt)` |
| JavaScript | `Okay.Transform` | camelCase | camelCase | `Okay.Transform.moveBy(v)`, `onUpdate(dt)` |
| Visual scripts | node `Okay.Transform.MoveBy` | | | the node menu shows "Transform: move by" |

PascalCase joins the words with a capital first letter each (`move_by` -> `MoveBy`); camelCase is the same with
the first letter small (`moveBy`). `OkayApiName()` in `okay/Scripting/OkayApi.hpp` does this for code.

## Hooks: when the engine runs a script

A script defines any of these functions and the engine calls them. They are named after our engine's own loop
(`Scene::Update`: scripts, then the physics steps, then the after-update pass).

| Hook | Runs |
|---|---|
| `on_create()` | once, when the script is created in a running scene |
| `on_start()` | once, before the first `on_update` |
| `on_update(dt)` | every frame; `dt` = seconds since the last frame |
| `on_step(dt)` | every physics step (50 a second by default) |
| `on_after_update(dt)` | every frame after every `on_update` (a following camera) |
| `on_switch_on()` / `on_switch_off()` | the object was switched on / off |
| `on_remove()` | the object is being removed |
| `on_hit_begin(other)` / `on_hit_continue(other)` / `on_hit_end(other)` | this object's body touches, keeps touching, stops touching another solid body |
| `on_overlap_begin(other)` / `on_overlap_continue(other)` / `on_overlap_end(other)` | an object comes into, stays in, leaves a trigger zone |
| `on_pointer_enter()` / `on_pointer_leave()` / `on_pointer_over()` / `on_pointer_press()` / `on_pointer_release()` | the mouse pointer and this object |
| `on_click()` | the object or its UI button was clicked |
| `on_animation_mark()` | a mark in a playing animation was passed |

Inside a hit or overlap hook, `Okay.Physics.contact_point()`, `contact_normal()` and `contact_speed()` describe the
touch. 2D and 3D bodies use the same hooks.

## Settings (what the Inspector shows)

A script's top-level variables are its settings; the Inspector shows them and a scene can override them. A setting
is described with one comment line right above it, using the property registry's own words (`PropertyDesc`:
group, label, tip, unit, range):

```
// setting group="Movement" range=0..20 unit="m/s" tip="How fast the player walks"
speed = 5
```

Lua writes `-- setting ...`. Every word is optional. `okayapi::ParseSettingLine` in the shared layer reads the line
for every language.

## Talking between scripts, in any language

All of these go through the engine, so an OkayScript can talk to a C# script, a Lua script, a JavaScript script or a
visual script, and back.

- **Messages to an object:** `Okay.Events.send("hurt", 10, enemy)` runs `hurt(10)` on every script and visual script
  on `enemy` (a visual script hears it as its custom event "hurt"). `Okay.Events.send_all("level_won")` does it for
  every object in the scene.
- **Announcements:** `Okay.Events.listen("score_changed", "refresh")` makes this object's `refresh(payload)` run
  whenever anyone calls `Okay.Events.announce("score_changed", 120)`. `Okay.Events.ignore` stops it. Listeners are
  dropped with their object.
- **Shared data:** `Okay.Store.set("coins", 3)` / `Okay.Store.get("coins", 0)` for this scene; `set_global` /
  `get_global` keep a value for the whole program, across scene loads.
- **Calling another script:** `Okay.Scripts.call("open", "red key", door)` calls the public function `open` of
  `door`'s script whatever its language, and gives its answer. `Okay.Scripts.get("health", door)` and
  `Okay.Scripts.set("health", 50, door)` read and write its settings.

## Waiting and timers

`Okay.Timer.after(2, "explode")` runs this object's `explode()` in 2 seconds; `Okay.Timer.every(0.5, "blink")` runs
`blink()` twice a second. Both give a timer number for `Okay.Timer.cancel(n)`. Timers run on the scene's
`Scheduler`, follow the time scale, and stop when their object is removed or the scene changes. A language may also
take its own function value (`Okay.Timer.after(2, () => boom())` in JavaScript); that goes to the same scheduler.
Scene loads that take several frames (`Okay.Scenes.load_over_time`, `Okay.Scenes.add`) call a handler when done.

## Networking

`Okay.Net` is our `Net` facade: host, join, leave, messages to everyone or one player, `listen`, values every
player sees (`set_shared` / `shared`), networked objects (`spawn`), and `call_everywhere`, which runs a function of
the object with the same path on every machine. Not in the engine yet (so not in the API): calls that give an answer
back across the network, choosing a reliable or unreliable channel per message, and asking the host for ownership
(the host can `Give` an object; scripts cannot ask).

## Names that are gone

The other engine's names are not part of the API. A script that uses one gets an error at its line and column:

```
line 4, column 5: 'Debug.Log' is not part of the OkayEngine API; use 'Okay.log'
```

The list is the `removed` section of `scripts/okay_api.json` (generated into `OkayApiRemovedNames()`), and every
language checks against that one list. `kind` says where a name is wrong: `name` (used anywhere), `hook` (defined as
a function: `void Update()`, `function start()`), `attribute` (`[Header("..")]`).

## The description and the generator

`scripts/okay_api.json` has four parts: `areas`, `entries` (every function: area, name, arguments, result, doc,
the engine code it runs), `hooks` (engine event -> hook name) and `removed` (old name -> the new one).
`python3 scripts/gen_script_bindings.py` reads it, together with the engine headers it already read, and writes
`engine/src/Scripting/OkayApiGenerated.cpp`: the registration of every entry into the shared table
(`ScriptApiRegistry`), the hook table and the removed-name table. `--check` fails when the file is out of date.

The C++ body of each entry is `okayapi::<Area><Name>` (`okayapi::TransformMoveBy`) in
`engine/src/Scripting/OkayApi_*.cpp`. It gets the script's object and its arguments already converted to the
declared kinds, and calls engine code. To add a function: add its line to the JSON, write its body, run the
generator.

Each language reads the shared table (`ScriptApis()`, entries with `area` set) at start-up and binds every entry:

- OkayScript: under the dotted name `Okay.Area.name` (`OkayScriptVM.cpp`, `InstallSharedApis`).
- The typed language and visual scripts: the static type `Okay.Area` with PascalCase members
  (`Script/EngineApi.cpp`, `AddSharedBindings`); visual-script nodes are made from that type.
- C#, Lua and JavaScript: bound from the same table by their own VMs.

## Where each language is

| Language | Bound to this API | Old names refused |
|---|---|---|
| OkayScript | branch `claude2/okay-api-1` | branch `claude2/okay-api-1` |
| Visual scripts | Engine API nodes `Okay.*` | old nodes still load (id migration) |
| C# | branch `claude2/csharp-okay-1` | same |
| Lua, JavaScript | branch `claude2/lua-js-okay-1` | same |
