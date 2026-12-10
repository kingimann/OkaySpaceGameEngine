# OkayScript language guide

> **What this is:** the complete reference for OkayScript, our own scripting language: a beginner part (everything a
> first game needs) and an advanced part (classes, events, closures, generators, modules, errors, the debugger, hot
> reload, the command line and how the language is built).
>
> **Status:** language completed and audited 2026-11-30 (branch `claude2/okayscript-lang-1`). Every form below runs and
> is checked by a test: `okayscript_lang_language` (the whole language, error lines and columns, the debugger,
> autocomplete), `okayscript_lang_vm` (about 110 recorded programs), `okayscript_engine_lang` (scripts on objects in a
> scene change real engine state, the engine debugger stops in them, hot reload keeps their state).
>
> **Last checked:** 2026-11-30. **Verified:** the `okayscript/` library and CLI tests (51, all pass on Linux). **Not run
> yet:** the engine side (`okayscript_engine_lang`, the debugger bridge, the hot reload carrier, the editor completion
> hook) compiled syntax-only for `OkayScriptVM.cpp`; the engine tests (`scripting`, `starter_script`, `examples_work`,
> `okayscript_bench` ...) were not run after these changes; the editor file `ScriptEditorAppHost.cpp` was not compiled.

OkayScript is designed for this engine: short to write, forgiving while you learn, and complete enough for a whole
game. The engine functions a script calls (moving objects, input, sound, UI) are the OkayEngine API, described in
[okay_api.md](okay_api.md); this page is the language itself. The language is the `okayscript/` library: the editor,
the player and the `okayscript` command line all run the same code.

## Contents

- Part 1, beginners: [A first script](#a-first-script), [Values](#values), [Variables](#variables),
  [Operators](#operators), [Conditions](#conditions), [Loops](#loops), [Functions](#functions),
  [Lists and maps](#lists-and-maps), [Text](#text), [When something goes wrong](#when-something-goes-wrong)
- Part 2, advanced: [Lambdas, closures and callbacks](#lambdas-closures-and-callbacks), [Classes](#classes),
  [Events](#events), [Error handling](#error-handling), [Generators](#generators), [Modules](#modules),
  [Unpacking](#unpacking), [Whole numbers and bits](#whole-numbers-and-bits), [Debugging](#debugging),
  [Hot reload](#hot-reload), [Autocomplete](#autocomplete), [The command line](#the-command-line),
  [How it runs](#how-it-runs), [Rules worth knowing](#rules-worth-knowing), [What is not there](#what-is-not-there)

# Part 1: beginners

## A first script

A script is a file attached to an object (the Script component). Its top-level variables are its settings (the
Inspector shows them) and the engine calls its hook functions by name:

```
var speed = 2          // a setting: the Inspector shows it
var steps = 0          // a variable the script keeps between frames

function on_start() {  // runs once, before the first frame
    steps = 0
}

function on_update(dt) {   // runs every frame; dt is the seconds since the last frame
    steps += 1
}
```

The hooks (`on_start`, `on_update`, `on_hit_begin` ...) and the engine functions are listed in
[okay_api.md](okay_api.md). A new OkayScript file starts with exactly this shape (Script Editor, New Script).

The examples on this page use `print(...)`, which the `okayscript` command line has. In a game script write
`Okay.log(...)`: it goes to the editor's Console (`print` and the other engine's names, such as `Start` and `Update`,
are not part of the OkayEngine API, and a script that uses one says so at its line and column).

Comments are `// ...`, `# ...` or `/* ... */`. Semicolons are optional; a statement ends at the end of its line when
it is complete.

## Values

| Kind | Written | Notes |
|---|---|---|
| number | `3`, `2.5`, `-1` | 32-bit decimal numbers (the engine's own) |
| whole number | `123L` | 64-bit and exact (advanced, below) |
| bool | `true`, `false` | |
| text | `"hello"`, `'a'` | escapes `\n`, `\t`, `\"`, `\\` |
| list | `[1, 2, 3]` | numbered from 0 |
| map | `{"hp": 3, name: "orc"}` | text keys |
| null | `null` | an empty value; reads as 0 |
| vector | from the engine API | three numbers x, y, z |

`value is kind` asks what a value is: `x is number`, `is int` (a whole number), `is string`, `is bool`, `is list`,
`is map`, `is function`, `is event`, `is vector`, `is null`, or a class name.

## Variables

```
var lives = 3            // any kind of value
const maxLives = 5       // can't change: assigning again is an error
int coins = 0            // typed: an int drops decimals (7 / 2 gives 3)
string name = "Ann"      // putting a number in it is an error
lives = lives - 1
```

Typed variables use the C++-style type names (2026-12-04): `int`, `long`, `short`, `signed char`, `unsigned char`,
`unsigned short`, `unsigned int`, `unsigned long`, `float`, `double`, `bool`, `char`, `string`, `string_view`. The
older words (`i32`, `u8`, `f64`, `str`, `String`, `byte`, `uint`, `decimal`, ...) are errors that name the word to
write. (`str(5)`, the function that turns a value into text, is not a type and still works.)

A variable declared at the top of the file is a global: every function sees it. A variable declared inside a
function is that function's own (a local); each call gets fresh ones. Blocks (`if`, loops) do not make a new scope.

## Operators

| | |
|---|---|
| maths | `+ - * / %` (`x / 0` gives 0, not a crash) |
| compare | `== != < > <= >=` (texts compare by their letters: `"apple" < "banana"`) |
| logic | `&& || !` (`and`/`or` stop early) |
| change | `= += -= *= /= %= ++ --` |
| choose | `cond ? a : b`, `a ?? b` (b when a is null), `x ??= v` |
| safe member | `obj?.name` (null instead of an error when obj is null) |
| bits | `& | ^ ~ << >>` (on the whole part of a number) |
| type test | `x is Enemy` |

`+` joins text when either side is text: `"HP " + 3` is `"HP 3"`.

## Conditions

```
if (hp <= 0) {
    print("dead")
} else if (hp < 10) {
    print("low")
} else print("fine")      // one statement needs no braces

switch (weapon) {
    case "sword": damage = 5; break
    case "bow":   damage = 3; break
    default:      damage = 1
}
```

In the engine a case without `break` runs on into the next one. `okayscript script` follows compiled OkayScript
instead: a case leaves the switch at its end, and `case 1, 2:` (or `case 1: case 2:`) shares one body (design note
128 of `okayscript_systems_design.md`).

## Loops

```
for (var i = 0; i < 10; i++) { ... }
for item in items { ... }                 // each item of a list (or each key of a map)
foreach (var item in items) { ... }       // the same
for [i, item] in enumerate(items) { ... } // the place and the item
while (enemies > 0) { ... }
do { ... } while (again)
```

`break` leaves a loop, `continue` goes to its next turn.

## Functions

```
function damage(base, bonus = 2) {        // bonus has a default
    return base + bonus
}
damage(5)                                  // 7
damage(bonus: 10, base: 1)                 // named arguments: 11
```

Giving a function more values than it has parameters is an error that names the function; a missing one is 0 (or its
default). A function can call itself (up to 200 calls deep; deeper is a clear error, not a crash).

## Lists and maps

```
var xs = [3, 1, 2]
xs.Add(5)              // or xs.push(5)
xs.sort()              // [1, 2, 3, 5]
print(xs[0], xs.Count, len(xs))
xs.RemoveAt(0)

var m = {}             // an empty map
m["hp"] = 3
m.mp = 2               // the same as m["mp"] = 2
print(m.Count, m.keys(), m.has("hp"), m.get("xp", 0))
for key in m print(key, m[key])
```

Lists and maps are shared: `var b = a` gives two names for one list. A list's places are numbers: writing
`xs["name"]` is an error that tells you to use a map. A typed `int[] xs = {}` (with a type) is an empty list.

Useful methods: lists `Add Insert Remove RemoveAt RemoveLast Contains IndexOf Clear Sort Reverse Count Length Find map
filter reduce find any all for_each slice join`; maps `Add Set Get Has Contains keys values items has get set ContainsKey
Remove Clear Count Length`. The names Add, Remove, RemoveAt, RemoveLast, Clear, Count, Contains and Find mean the same as
in compiled OkayScript (design note 126 of `okayscript_systems_design.md`); with a declared type (`List<int> xs = [1,
2]`, `Map<string, long> m = {}`) `okayscript script` converts and checks what goes in, as compiled code does.

## Text

```
var name = "Ann"
var hp = 3.14159
print($"{name} has {hp:.1f} hp")           // $"..." puts values in; {x:.2f} formats them
print(format("{0} has {1:.1f} hp", name, hp))
print("a,b,c".split(","), name.upper(), name[0], name.Length)
var poem = """
many lines,
no escapes"""
```

Format specs after `:` are `.2f` (decimals), `>8` / `<8` / `^8` (width), `08.3f` (zeros), `x` (hex), `,`
(thousands), `.0%` (percent), `e`. `int("42")`, `float("2.5")` and `str(5)` convert.

## When something goes wrong

Every error names the line and the column where the statement starts:

```
player.okay:12:5: 'jump' isn't a method of speed (a number)
player.okay:3:13: parse error: expected ')', got '{'
```

The Script Editor shows syntax errors as you type (all of them, not just the first) and runtime errors in the
Console. Messages say what to do: `'x' is a number, not a function, so it can't be called`, `f() takes 1 value, but
this call gives it 3`, `'lives' is const, so it can't change after it's set`.

# Part 2: advanced

## Lambdas, closures and callbacks

```
var double = x => x * 2
var add = (a, b) => { return a + b }
var mul = function (a, b) { return a * b }   // the same as a lambda
print([1, 2, 3].map(x => x * x))             // [1, 4, 9]

function counter() {
    var n = 0
    function next() { n += 1; return n }     // a local function: it keeps n
    return next
}
var c = counter()
c(); c()
print(c())                                   // 3
```

A lambda or local function keeps the variables it uses from the function it was made in (closures, by reference: it
sees later changes). A loop variable is one variable for the whole function, so lambdas made in a loop all see its
last value; copy it into a local first if you need each value. Calling any value works: `f(1)(2)`, `fs[0](x)`.

## Classes

```
class Animal {
    public var name = "?"              // public: readable from outside
    var secret = 1                     // private to the class
    public constructor(n) { name = n } // what `new Animal(..)` runs (one per number of values; private without `public`)
    destructor() { print("bye " + name) }   // runs once no reference to the object is left
    public function Speak() { return name + " makes a sound" }
    public static var made = 0         // one copy for the class: Animal.made
    public static function Make(n) { made += 1; return new Animal(n) }
    public int Legs { get { return 4 } }   // a property
}
class Dog : Animal {
    public constructor(n) { super(n) }
    public function Speak() { return super.Speak() + ": woof" }
    public function ToString() { return "Dog " + name }   // used by print and $"..."
}
var d = new Dog("Rex")
print(d.Speak(), d is Animal)
```

Members are private unless they say `public` (anyone) or `internal` (any code of the script file): a private member is
for the class's own code and the classes that extend it, on any object of the class (design note 75); a constructor
too, so `new P(..)` from outside needs `public constructor`. `protected` is refused (OS2191) and a destructor takes no
word (OS2192). A property's accessor may be less visible (`public int Hp { get { .. } private set { .. } }`), and a
property's name alone inside a method runs its accessor. `new P(y: 4, x: 1)` names its arguments as any call can.
`this.name` names a field when a parameter has the same name.
Functions and methods are written `function Name(params) [-> type]` (since 2026-12-05; `void F()`, `int F()`,
`name(..) { }` and a constructor named like its class are refused with OS2101, saying what to write). A destructor
runs when the call that let go of the object's last reference returns, or when the top-level code ends; objects still
referenced when the script stops, or held in a cycle, never run it.
Operators can be defined: `public static V2 operator +(V2 a, V2 b) { ... }` (+ - * / % == != < > <= >=).
Objects compare by identity (`==` is true only for the same object).

## Events

```
event Died                              // declare
Died += OnDied                          // subscribe a function ...
Died += who => print(who, "fell")       // ... or a lambda
Died("orc")                             // raise: every listener runs, in order
Died -= OnDied                          // unsubscribe
```

A class can have events too; each object then has its own listeners:

```
class Enemy {
    public event Died
    public function Hit() { Died(name) }      // raise it from inside
}
var orc = new Enemy()
orc.Died += who => print(who, "fell")         // listen to this one object
```

The engine raises its own events the same way (`on_click += ...` adds a listener to a hook without replacing the
function). Messages between objects and between languages go through `Okay.Events` ([okay_api.md](okay_api.md)).

## Error handling

```
try {
    risky()
    throw "out of arrows"              // throw any value: text, a map, an object
} catch (e) {                          // e is the thrown value (an error's message for a runtime error)
    print("problem:", e)
} finally {
    print("always runs")               // on every way out: normal, error, return, break
}
try { nope() } catch (Error e) { print(e.message, e.line) }   // a typed catch gives {message, line, value}
```

## Generators

A function with `yield value` makes a generator: calling it runs nothing until values are asked for.

```
function evens(limit) { for (var i = 0; i < limit; i += 2) yield i }
for x in evens(7) print(x)        // 0 2 4 6
var g = evens(4)
print(g.next(), g.next(), g.done())
```

`yield return wait(...)` inside a coroutine is the engine's wait across frames (the API page lists the waits).

## Modules

```
import "tools/mathx.okay" as mx      // runs the file once, in its own namespace
print(mx.clamp01(1.5))
```

The `okayscript` command line finds the file next to the importing one. Game scripts in the engine have no file
access, so `import` there is a runtime error that says so (share code between scripts with `Okay.Scripts` instead).

## Unpacking

```
var [a, b] = [1, 2]
[a, b] = [b, a]                        // swap
var {x, y: py} = {x: 3, y: 4}
for [i, name] in enumerate(names) { ... }
foreach (var {name, hp} in enemies) { ... }
```

## Whole numbers and bits

`123L`, `long(x)` and `int64(x)` make exact 64-bit whole numbers in the command line and in embedders
(`okayscript::Value`). Maths between whole numbers stays exact (`/` drops the fraction). In the engine every number
is the engine's 32-bit decimal, so `123L` is the number 123. `& | ^ ~ << >>` work on the whole part.

## Debugging

**In the editor** (the shared script debugger, [debugging.md](debugging.md)): click the gutter to set a breakpoint
in an OkayScript file, press Play; the game stops before that line and the Script Editor shows the call stack (each
function and the line it is on), the locals of the selected frame, the globals and the watches. Step into, step over,
step out and continue work by call depth. An error nothing catches stops the game at its line too, while its
variables still exist. A watch can be any expression (`hp * 2`, `enemies.Count`); a name that does not exist there
is reported, not read as 0.

**On the command line:** `okayscript --debug game.okay` stops at the first statement and reads commands:

| Command | Does |
|---|---|
| `b 12` / `d 12` | set / remove a breakpoint on line 12 |
| `c` | continue to the next breakpoint |
| `s`, `n`, `o` | step into, over (next line here), out (back in the caller) |
| `bt`, `f 1` | the call stack, choose frame 1 |
| `l`, `g` | the frame's locals, the globals |
| `p hp * 2` | work out an expression in the frame |
| `q` | stop the program |

**For embedders:** set `Runtime::debug` to a `BasicDebugHook` (`okayscript/Runtime.hpp`); the machine calls
`AtLine(rt, line, depth)` before every statement while `Active()` and `AtError` for an error nothing will catch.
`DebugStack()`, `DebugLocals(frame)`, `DebugGlobals()` and `DebugEvaluate(expr, frame, out, error)` show the program.
`okayscript/Debug.hpp` has a ready controller (`LineDebugger`: breakpoints, step into / over / out, pause). The engine
plugs the same hook into its `ScriptDebugger` (`OkayScriptDebugBridge` in `engine/src/Scripting/OkayScriptVMInternal.hpp`),
and only while the debugger may stop, so a game without one pays one null test per statement.

## Hot reload

While the game runs, saving an OkayScript file swaps the new version in: it is checked first (a file saved half-typed
never runs any of its code, and the old version keeps running), then loaded fresh, and the running object keeps:

- every global whose name and kind of value are the same in both versions (a setting changed in the file keeps the
  running value; a new variable starts at its new value);
- `static` variables and class statics with the same names;
- the `Event += Handler` listeners that name a function the new version still has.

Lambda listeners, running coroutines and timers belong to the old code and stop; the editor's Console lists what was
kept and what was dropped. How the editor watches files: [hot_reload.md](hot_reload.md).

## Autocomplete

`okayscript::CompleteAt(source, line, column, hostNames)` (`okayscript/Complete.hpp`) gives what can be typed at the
caret: the parameters and locals of the function the caret is in (only those declared above it), the file's
functions, classes, events, globals and modules, the keywords, and the host's names (the engine API). After a dot it
gives the fields and methods of a class object (`var e = new Enemy()` then `e.`), a class's statics (`Enemy.`), the
class's own members (`this.`), or a value's methods. It reads tokens, not a parsed program, so code that does not
compile yet still completes. `LanguageKeywords()` is the keyword list.

## The command line

`okayscript file.okay [args]` runs a program: the top level, then `main()` if it has one (given `args`). Shipped as
`Tools\okayscript.exe`.

| | |
|---|---|
| `okayscript -e "print(1 + 2)"` | run code given on the command line |
| `okayscript --compile game.okay` | save bytecode (`game.okbc`), checked when it is run |
| `okayscript --verify x.okbc`, `--disasm file` | look inside bytecode |
| `--max-instructions N`, `--max-memory 64M`, `--max-depth N` | stop a runaway program with a clear error |
| `--debug` | the debugger prompt (above) |

The command line adds `print`, `input`, `exit` and a small system library (files, folders, `env`, `sleep`); game
scripts never get file or process access. Exit codes: 0 ok, 1 runtime error, 2 syntax error, 64 usage, 66 unreadable
file.

## How it runs

Source text goes through our own lexer, parser and compiler to bytecode, which our own stack machine runs
(`okayscript/`; design in [okayscript_vm.md](okayscript_vm.md), instruction set and `.okbc` files in
[okayscript_bytecode.md](okayscript_bytecode.md)). Every syntax form compiles to instructions that do something;
syntax the language does not have (`interface`, `delegate`, a stray value inside a class) is a parse error that says
what to write instead.

- **No JIT, no AOT.** OkayScript has no compiler to machine code, and none is planned now: the effort goes into a
  correct, fast bytecode machine (variable and call caches, frame slots, constant folding, fused compare-and-jump;
  the `okayscript_bench` test guards its speed). Our C/C++ compilers (okay-cc, okay-ms) do not compile OkayScript.
  Programs can be precompiled to checked bytecode (`.okbc`); exported games still ship the source text (carrying
  `.okbc` in exports is round VM4, off by the owner's default).
- **One OkayScript.** The engine's language id `okayscript` is this library. The older typed front-end
  `okayscript-next` (`engine/src/Script/`: lexer, parser, checker and tree-walking interpreter for `class X :
  Behaviour` scripts) is not a second OkayScript any more: it is the base of our C# interpreter (language `csharp`,
  `CSharpScriptVM`), and New Script does not offer `okayscript-next`. Its id still loads so old scenes keep working.
  Nothing was removed: both are tested and in use.

## Rules worth knowing

- In the engine a name nobody set reads as 0 (the engine has always worked this way; the debugger's watches say when a
  name does not exist). The `okayscript` command line (`Limits::unknownNamesAreErrors`, since 2026-12-08) makes it an
  error with its line and column instead, as the native compiler does.
- Scoping is dynamic for plain functions: a function also sees the locals of the functions that called it. Lambdas and
  local functions keep the variables of the code they were made in.
- An index outside a list reads as 0; `"text"[9]` is `""`.
- Inside the engine, builtins are found before script functions of the same name; in the command line, the script's
  own functions come first.
- The engine reports runtime errors with their line in the Console ("line 12: ...").

## What is not there

- No `interface`, `delegate`, generic classes of your own, or `is` with a pattern (`x is Enemy e`). Classes, lambdas
  and events cover those uses; the parser says so when it meets one. (`async function`, `await`, `delay(ms)` and
  `emit` arrived on 2026-12-05: see the wiki's Multithreading and Async page; in the engine, tasks run once a frame
  in game time.)
- A recursive local function (or a lambda kept in a variable it uses itself) is never freed: reference counting, no
  cycle collector (round VM5).
- Columns point at the start of the statement, not at the exact operator that failed.
- In the engine the editor's completion list is the Script Editor's own; wiring `CompleteAt` into the popup is the
  Script Editor's (tooling) next step.
