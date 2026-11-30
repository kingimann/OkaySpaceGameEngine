# Lua scripts (okay::lua)

> **Status (2026-11-30, branch `claude2/lua-js-okay-1`):** Lua is bound to the OkayEngine script API (`Okay.*`), the
> other engine's names are refused, and the shared debugger and hot reload work. Tested on Linux: `lua_js_debug`
> (101 checks, 0 failures); `lua_script` / `js_script` last full run had 4 / 1 failures that were test expectations
> (fixed after, rerun not finished when work stopped). Not run: `starter_script`, `script_ide`, `scripting`, `vs_types`,
> `examples_work`, `display_names`, `okay_api`, `scripting_examples`, precheck. Unfinished: `setting` lines in the
> Inspector, okay.js (web) still on the older API, nothing built on Windows.

Internal record of our own Lua interpreter and how `.lua` scripts bind to the engine. Feature map row 13.3.

## Where it came from

Everything here was written from the **Lua 5.4 Reference Manual** (the language and library specification) and
general compiler and interpreter techniques. No code from the reference implementation, LuaJIT, MoonSharp, NLua or any
other Lua implementation was used, ported or followed (CLAUDE.md rule 19a). Per file:

| File | Written from |
| --- | --- |
| `engine/include/okay/Lua/Lua.hpp` | manual 2.1 (values and types), 2.4 (metatables), 2.6 (coroutines); our own object layout |
| `engine/src/Lua/LuaCode.hpp` | our own bytecode design: a stack machine whose bottom slots are the locals |
| `engine/src/Lua/LuaCompiler.cpp` | manual 3.1 (lexical conventions), 3.2-3.5 (variables, statements, expressions, scoping), 3.4.8 (precedence), 9 (complete syntax); the "expression descriptor" technique of one-pass compilers |
| `engine/src/Lua/LuaState.cpp` | manual 2.1, 2.4, 2.5 (we do a plain stop-the-world mark and sweep; 2.5.3 finalizers; 2.5.4 weak tables), 2.6, 3.3.5 (for loops), 3.3.8 (to-be-closed variables), 3.4.1-3.4.4 and 3.4.7 (arithmetic, conversions, comparisons, length); open-addressing hash tables; the engine's string hash (`StringId::HashOf`) |
| `engine/src/Lua/LuaLibBase.cpp` | manual 6.1 (basic functions), 6.2 (coroutine), 6.7 (math), 6.9 (os, safe part only); random numbers from `okay::Random` (Core/Random.hpp) |
| `engine/src/Lua/LuaLibString.cpp` | manual 6.4, 6.4.1 (string functions and patterns) and 6.4.2 (pack format strings); our own backtracking matcher and format reader |
| `engine/src/Lua/LuaLibTable.cpp` | manual 6.6 (table functions); our own quicksort |
| `engine/src/Lua/LuaLibUtf8.cpp` | manual 6.5 (UTF-8 support) and the UTF-8 encoding rules |
| `engine/src/Lua/LuaScriptVM.cpp` | the engine's `IScriptVM` interface and the OkayEngine script API (`docs/scripting/okay_api.md`, `okay/Scripting/OkayApi.hpp`, the shared table `ScriptApis()`); the debugger interface (`okay/Scripting/ScriptDebug.hpp`) and hot reload (`okay/Scripting/ScriptHotReload.hpp`) |

Why bytecode and not a tree-walker: coroutines must not use operating system threads (rule 21a). With an explicit frame
stack a yield saves the frames and returns; resuming continues the same loop. The instruction counter for the run budget
also has one natural place.

## Language and library

Supported: the whole Lua 5.4 syntax (locals, `<const>`, `<close>`, multiple assignment and results, varargs,
closures, numeric and generic `for`, `goto` and labels, integer and float subtypes with `//` and the 5.4 conversion
rules, all string escapes, long strings and comments), metatables with `__index`, `__newindex`, `__call`, the
arithmetic and bitwise events, `__eq`, `__lt`, `__le`, `__len`, `__concat`, `__unm`, `__close`, `__tostring`, `__name`,
`__metatable`, `__pairs`, `__mode`, `__gc`; coroutines (`create`, `resume`, `yield`, `status`, `wrap`, `isyieldable`, `running`,
`close`); `error`, `pcall`, `xpcall` with "chunk:line:" positions and variable names ("attempt to index a nil value
(global 'foo')"); `load` for text chunks (with an environment).

Libraries (sandboxed): base (no `dofile`, `loadfile`, `require`; with `warn`), `string` (all functions but `dump`; `pack`,
`unpack` and `packsize` follow manual 6.4.2 with this build's sizes: int 4, long / integer / size_t 8, float 4,
double 8, native order little-endian, native maximum alignment 8), `table`, `math`, `coroutine`, `utf8`, `os.clock`, `os.time`, `os.date`, `os.difftime`, `debug.traceback`. Not
present: `io`, `os.execute`, `os.exit`, `os.getenv`, `os.remove`, `package`, the rest of `debug`.

Not supported (documented differences):
- `__gc` finalizers (manual 2.5.3) work for tables: `setmetatable` with a `__gc` field marks the table; when nothing
  reaches it any more, a collection clears its weak-value entries, keeps it alive for that cycle and calls `__gc`
  once, in reverse order of marking, at the end of the collection (a safe point). A finalizer may resurrect its
  object. An error in a finalizer prints "warning: error in __gc metamethod (...)" and does not stop the script.
  `State::Close()` runs the finalizers still pending, newest first (the manual's `lua_close`); the embedder calls it
  while its natives and print sink still work. Not done: game scripts (`LuaScriptVM`) are freed without `Close`
  (the scene may be half torn down), and engine userdata have no finalizers.
- Weak tables (`__mode` "k", "v", "kv") work; a weak-key table with strong values is an ephemeron table (its value
  is kept only while the key is reachable from elsewhere, converged during marking). Strings are never removed, as
  the manual says.
- Yielding works inside `pcall` and `xpcall` of a Lua function, inside Lua metamethods for `__index` (also a method
  lookup `obj:m()`), `__newindex`, the arithmetic and bitwise events, `__unm`, `__bnot`, `__len`, `__eq`, `__lt`,
  `__le` and `__concat` (also in a chain `a .. b .. c`), and inside `__close` on a block exit, `break`, `goto` or
  `return` (these run as frames of the interpreter loop, no C++ recursion). Still "attempt to yield across a C-call
  boundary", as in the reference interpreter: a metamethod or callback a library function calls (`tostring` ->
  `__tostring`, `pairs` -> `__pairs`, `table.sort`'s comparator, `string.gsub`'s function), `__gc`, a `__close` run
  by an error, and a native (engine) metamethod.
- Binary chunks: `load` refuses them.
- String comparison is by bytes (the C locale), character classes are ASCII.

Limits: an instruction budget (`State::SetBudget`; scripts get 20 million instructions per callback) that `pcall` can
not catch, a memory limit (`State::memoryLimit`, 256 MB), 200 nested native calls, 200 000 frames, 1 000 000 stack
slots, 200 syntax levels, strings up to 1 GB. Pattern matching and big string building count against the budget.

## Debugging and errors

- A runtime error names the line (`script:12: attempt to index a nil value (local 'enemy')`) and the Console line also
  has the call stack, taken before the frames are left (`stack traceback: ... in function 'hit' ... in function
  'on_update'`); the chunk name is replaced by the script's file. `LuaScriptVM::LastTraceback()` keeps it.
- The shared script debugger (`okay/Scripting/ScriptDebug.hpp`, `docs/scripting/debugging.md`): `LuaScriptVM` is an
  `IDebugTarget` (call stack, the locals of each frame, the script's fields and globals, watches). The interpreter has a
  line hook (`State::lineHook`, called before the first instruction of each new line and on a jump back to a line) and
  an error hook (`State::errorHook`, for errors no `pcall` will catch, called before unwinding so the faulting frame's
  locals can be read). The compiler records each named local's slot and the instructions where it is in scope
  (`Proto::locals`). The VM sets the hooks only for a call that starts while the debugger may stop, so a game without
  breakpoints pays one test per instruction and nothing else. A watch is compiled as `return <expression>` with an
  environment holding the frame's locals whose lookups fall back to the globals.
- Library: `debug.traceback([message])` (the rest of the `debug` library stays out: it reaches other functions'
  locals and metatables) and `warn(...)` (to the Console as "Lua warning: ..."; `warn("@off")` / `warn("@on")`).
- Hot reload (`okay/Scripting/ScriptHotReload.hpp`): the "lua" state carrier (`LuaScriptVM::CarryState`) copies every
  field of the script table and every script global that the new version also has with the same kind of value; tables
  are copied deeply (cycles kept), vectors and object references cross, functions and coroutines do not (the new code
  brings its own). Tests: `lua_js_debug`.

## Scripts on objects: the OkayEngine API

Lua scripts use the OkayEngine script API (`docs/scripting/okay_api.md`), the same one every language of the engine
uses, spelled snake_case. Nothing of another engine's API is left: no `GameObject`, `Transform`, `Input.GetKey`,
`Time.deltaTime`, `Debug.Log`, `GetComponent`, `Start` / `Update`.

```lua
local Player = { speed = 5 }          -- fields are the Inspector settings

function Player:on_start()
    Okay.log("ready: " .. Okay.Objects.name())
end

function Player:on_update(dt)
    if Okay.Input.key_held("d") then
        Okay.Transform.move_by(Vector3(self.speed * dt, 0, 0))
    end
end

function Player:on_overlap_begin(other)
    Okay.Events.send("picked_up", 1, other)      -- runs picked_up(1) on other's scripts, any language
end

return Player
```

- **Hooks**: a function of the returned table (or a global function, for a script that returns nothing) named like an
  API hook: `on_create`, `on_start`, `on_update(dt)`, `on_step(dt)`, `on_after_update(dt)`, `on_switch_on`,
  `on_switch_off`, `on_remove`, `on_hit_begin(other)` / `on_hit_continue` / `on_hit_end`, `on_overlap_begin(other)`
  / `on_overlap_continue` / `on_overlap_end`, the pointer hooks, `on_click`, `on_animation_mark`. The engine's event
  names map to them through `OkayApiHooks()`. Any other function is public: `Okay.Events.send`, `Okay.Scripts.call`,
  timers and listeners from any language reach it by its name.
- **The engine**: the table `Okay` with one table per area (`Okay.Time`, `Okay.Objects`, `Okay.Transform`,
  `Okay.Physics`, `Okay.Input`, `Okay.Audio`, `Okay.Animation`, `Okay.UI`, `Okay.Camera`, `Okay.Net`, `Okay.Timer`,
  `Okay.Events`, `Okay.Store`, `Okay.Scripts`, `Okay.Scenes`, `Okay.Save`, `Okay.Inventory`, `Okay.Math`) and
  `Okay.log` / `Okay.warn` / `Okay.error`. Each function is an entry of the shared table (`ScriptApis()`, generated from
  `scripts/okay_api.json`); Lua only converts its values (`CallScriptApiChecked`), so the engine work is written once
  in C++. The object a call acts on is the last argument and may be left out (then it is the script's own object);
  it may be an object reference or an object's name. A call the target can't do (no body for `Okay.Physics.push`)
  writes one warning per line of the script to the Console and gives the empty answer (0, false, "", a zero vector).
  The API tables are read-only; a misspelled name is an error that names the nearest real one
  ("'Okay.Transform.move_bye' is not part of the OkayEngine API; did you mean 'Okay.Transform.move_by'?").
- **Function values**: `Okay.Timer.after(2, function() ... end)` and `Okay.Timer.every` also take a Lua function; it
  runs on the scene's scheduler like a handler name does, and is dropped when the object goes or the script is hot
  swapped.
- **Values**: numbers, booleans, strings; `Vector3(x, y, z)` (or `Vector3.new`) with `x`, `y`, `z`, `+ - * /`, unary
  `-`, `==`, `tostring`, `..` and the methods `v:length()`, `v:length_squared()`, `v:normalized()`, `v:copy()`,
  `v:dot(w)`, `v:cross(w)`, `v:distance(w)`, `v:lerp(w, t)`; objects are references (userdata holding the object
  id, compared with `==`, `tostring` gives "object 'Name'"): what an object is, is asked through the areas
  (`Okay.Objects.name(obj)`, `Okay.Transform.position(obj)`); a removed object is never freed memory. Lists are
  sequences (`{a, b, c}`), colours `{r = , g = , b = , a = }`.
- **Names of the other engine's API** are refused when a script is loaded or checked, with the line, the column and the
  replacement ("line 4, column 5: 'Debug.Log' is not part of the OkayEngine API; use 'Okay.log'"): one list for every
  language (`FindRemovedApiUses`, the `removed` part of `scripts/okay_api.json`), also hooks defined with an old name
  (`function M:Update`).
- **Talking across languages**: `Okay.Events.send` / `send_all` / `listen` / `announce`, `Okay.Store`,
  `Okay.Scripts.call` / `get` / `set` all go through the engine, so a Lua script and a JavaScript, C#, OkayScript or
  visual script on another object send and receive messages, share values and call each other's public functions.
  Tests: `lua_script` and `js_script` run the same game scripts in both languages and check the engine state after
  Play frames (`tests/okay_api_script_cases.hpp`), including a Lua script and a JavaScript script talking both ways.

Each script object has its own interpreter (`LuaScriptVM` owns one `okay::lua::State`); share data through the API.

## Editor

The Script Editor gets the Lua words, the API names (`Okay.Transform.move_by` ...) and hooks for completion
(`LuaScriptVM::CompletionNames`, `CompletionMembers` after `Okay.` and `Okay.<Area>.`), hover text with the signature
and the description (`CompletionDoc`), warnings for API names that do not exist and hooks that are misspelled
(`Lint`), errors for the other engine's names (`ValidateAll`), Format Document by blocks (`Format`), the Inspector's
settings from the returned table (`Settings`), and the New Script templates for Lua (behaviour, empty, trigger zone,
mover, timer).
