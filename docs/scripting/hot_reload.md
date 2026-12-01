# Script hot reload

> **Status (2026-12-01, branch `claude/okay-api`, the five scripting branches combined):** built and run on Linux:
> `script_debug_reload` passes, and `lua_js_debug` and `csharp_script` cover the other languages' hot reload. Not run
> on Windows; the editor's save-during-Play was not clicked in a window.

> **What this is:** while the game runs, a saved script is compiled again and swapped into every object that runs it. The
> objects keep their values. A version that does not compile leaves the old one running and says why.
> **Last checked:** 2026-12-01 (branch `claude/okay-api`).

## Using it

Press Play, change a script, save it (Ctrl+S in the Script Editor, or save it in an outside editor). The Console says
`[Hot reload] <file> on '<object>': new version running, N values kept`. If the new text does not compile, the Console shows
the error and the game keeps running the old version; fix it and save again.

What is kept: every variable (OkayScript and JavaScript globals, Lua table fields, C# fields) whose name still exists in the
new version and whose kind of value (number, text, bool, vector, colour, list, map, object) is the same. A variable whose
kind changed, or that is new, starts at the new version's value. Function values belong to the old version and are not
carried over. The new version's start hook does not run again: the object goes on from where it was.

A save while a script is stopped in the debugger goes in when it carries on.

An exported game does not watch its scripts unless started with the environment variable `OKAY_SCRIPT_HOT_RELOAD=1`
(a modding or live-tuning session).

## How it works

`engine/include/okay/Scripting/ScriptHotReload.hpp`, `engine/src/Scripting/ScriptHotReload.cpp`,
`ScriptComponent::HotSwap` (`engine/src/Components/ScriptComponent.cpp`):

1. The new text is checked with `IScriptVM::Validate` in a fresh VM of the same language (OkayScript checks without running
   anything); a failure stops here.
2. It is loaded into another fresh VM bound to the same object.
3. The language's **state carrier** copies the values across. The default one uses `GlobalNames` / `GetGlobal` /
   `SetGlobal`; a language whose state is not all reachable that way registers its own with
   `hotreload::RegisterStateCarrier(language, fn)`.
4. The new VM replaces the old one.

`hotreload::SetWatching(true)` (the editor sets it during Play) makes each Script component with a file look at the file's
time about twice a second. `hotreload::ReloadFile(scene, path, text)` swaps a text in at once (the Script Editor's save).
`hotreload::History()` keeps the last swaps; `onReload` is told about each.

Visual scripts already reload a saved graph into the objects that run it (`docs/scripting/visual_scripting.md`,
"Editing while paused").

## Tests

`script_debug_reload`: a real OkayScript component in a real scene moves and counts for 5 frames; the swapped-in version
keeps `count` (5, not the new 0), resets `label` (text became a number), adds `extra`, and then counts by 10 from 5 while the
object goes on moving from where it was; a broken save keeps the old version running; the file watch picks up a saved file
within the interval; `ReloadFile` swaps a text in.
