# Debugging scripts

> **Status (2026-12-01, branch `claude/okay-api`, the five scripting branches combined):** OkayScript, C#, Lua and
> JavaScript report to the debugger. Run on Linux: `script_debug_reload`, `lua_js_debug`, `csharp_script` (debugger
> part), `okayui_script_ide_app` (the panel's data). The editor's stops were not clicked in a real window; nothing run
> on Windows.

> **What this is:** the script debugger: breakpoints, stepping, the call stack, locals and watches, for every script language
> (OkayScript, C#, Lua, JavaScript) through one interface, and the bridge to the visual-script debugger.
> **Last checked:** 2026-12-01 (branch `claude/okay-api`).

## Using it in the editor

1. Open a script in the Script Editor (View > Editors & Tools > Script Editor).
2. Click the gutter left of a line, or press F9, to set a breakpoint (a red dot).
3. Press Play. When the line is about to run, the game freezes, the Script Editor shows the line marked, and the Console says
   where it stopped.
4. Run > Debugger Panel shows the call stack (click a frame to see its locals and jump to its line), the locals, and your
   watches (type any expression and press Enter; it is worked out again at every stop).
5. F8 continues, F10 steps over, F11 steps into, Shift+F11 steps out. Ctrl+F8 (or Run > Pause) stops at the next line any
   script runs.
6. A runtime error that is about to leave a script stops at the faulting line, with the error's text, while its locals still
   exist.

Stopping Play while frozen finishes the frozen frame first without stopping again, then stops.

## How it works

`engine/include/okay/Scripting/ScriptDebug.hpp`, `engine/src/Scripting/ScriptDebug.cpp`:

- `ScriptDebugger::Get()` keeps the breakpoints (file and 1-based line; a condition is optional; one can be switched off),
  the watches, the pending step and the pause request. File names match when they are equal or one ends with `/` + the
  other, so `Assets/Scripts/Player.okay` and `C:/Game/Assets/Scripts/Player.okay` are the same script.
- A **language backend** implements `IDebugTarget` (its call stack, the locals of any frame, its globals, and `Evaluate` for
  watches and conditions). Before each statement it asks `Active()` (one test while nothing is set) and, when true, calls
  `AtLine(target, file, line, depth)`. `depth` is how many script calls deep it is (1 = the function the engine called).
  Step Over stops at the next line at the same depth or shallower, Step Into at the next line anywhere, Step Out at the next
  line shallower. When a runtime error is about to leave the script it calls `AtError` while the faulting frame still exists.
- The **Script component** sets the running file around every call into its script (`ScriptFileScope`), so a backend that
  does not know file names can pass `""`. A script that lives only in the scene is named `scene:<object guid>/<n>`, the same
  key the Script Editor gives its tab.
- The **editor** installs `onStop` (`editor/ScriptEditorAppHost.cpp`, `ScriptDebuggerInstall`). During Play the game tick
  runs on the debugger fiber (`editor/GameFiber.hpp`, the one the visual-script debugger already used) whenever the
  debugger may stop; a stop switches back to the editor, which keeps drawing, and Continue or a Step resumes the tick
  exactly where it stopped. An exported game installs no handler, so nothing ever stops there.
- A breakpoint on a `.okayvs` file (its "line" is a node id) goes to the visual-script debugger (`VsDebugger`), so one call
  sets breakpoints for every kind of script. Visual scripts keep their own stop bar in the Visual Script window
  (`docs/scripting/visual_scripting.md`).

## Which languages report to it

| Language | Its side of the interface | Where |
|---|---|---|
| OkayScript | being added | branch `claude2/okayscript-lang-1` |
| C# | being added | branch `claude2/csharp-okay-1` |
| Lua, JavaScript | being added | branch `claude2/lua-js-okay-1` |
| Visual scripts | works (their own debugger, bridged for breakpoints) | `VisualScript/VsDebug` |

Until a language's branch lands, its scripts run normally and never stop: unverified for each language until its own test
drives a real stop.

## Tests

`script_debug_reload` (tests/test_script_debug_reload.cpp): breakpoints by relative and absolute names, a condition, a
switched-off breakpoint, pause, step over / into / out by call depth, watches at a stop (one that fails gives its error),
an error stop with the Script component's file name, nothing without a handler, the `.okayvs` bridge.

Written for this project from the general idea of a source-line debugger; no code or text from another engine or debugger.
