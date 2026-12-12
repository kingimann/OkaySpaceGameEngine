# Language Development Roadmap

This page says where compiled OkayScript stands: which stages of the plan are done, which are partly done, and what is
planned, with the date each was finished and where the details are. It is taken from the stage table (design note
section 11), the list of what the language still lacks (section 23.2), the reports of each stage (sections 13 to 54)
and `STATUS.md`, checked against the compiler on 2026-12-04 and brought up to date with main on 2026-12-06 (after #1575). Nothing here is a promise of dates: the plan has no dates,
only an order.

**Completeness audit (2026-12-08).** OkayScript was audited as a general-purpose systems language against what C++,
Rust, C# and Go offer: 548 features, each with its status, tests, platforms, source and dependencies, in the
repository file `okayscript/LANGUAGE_COMPLETENESS.md` (that file is the detailed record; this page is the summary). In
short: 165 features are Complete (most of them on the native compiler only), 114 Incomplete, 137 Inconsistent between
the native compiler and the script VM, 23 Experimental (never run on their real platform), 96 Missing, and 8 are
safety holes or wrong-code bugs that are being fixed first. The work order there puts those fixes first, then a test
that runs the same programs through both the native compiler and the VM, then one lexer, one number model, one parser
and one checker for both sides, then the library and language gaps.

**Language and systems gaps closed on 2026-12-09** (design note 116; native compiler, on linux-x64, the windows-x64
stand-ins and the linux-arm64 simulator; none of it is in the script VM yet, so the tracker rows stay Incomplete):
the bit assignments `<<= >>= &= |= ^=` ([Language Reference](Language-Reference#operators-and-precedence)); named
loops, `rows: for ..` with `break rows` and `continue rows`
([Functions and Control Flow](Functions-and-Control-Flow#named-loops)); type aliases, `type Name = Existing`
([Data Types](Data-Types-and-Variables#type-aliases)); checks while compiling, `const assert(condition, "message")`
([Data Types](Data-Types-and-Variables#checks-while-compiling-const-assert)); checked and saturating whole-number
arithmetic and `math.Narrow` ([Data Types](Data-Types-and-Variables#checked-and-saturating-arithmetic)); `ptr<void>`
and pointer differences ([Memory Management](Memory-Management#unsafe-and-raw-pointers)); the bit functions
`math.CountOnes`, `LeadingZeros`, `TrailingZeros`, `RotateLeft`, `RotateRight`, `SwapBytes`
([Data Types](Data-Types-and-Variables#bit-functions)). **Planned** from the same list, not started: the VM side of
the rest (bit assignments and named loops reached the VM on 2026-12-10, design note 137); `popcnt`/`lzcnt` on x86-64 behind a CPU level; an alias inside a function; `break` with a value.

**Type system and compile-time gaps closed on 2026-12-10** (design notes 150 and 151; native compiler on linux-x64,
the windows-x64 stand-ins and the linux-arm64 simulator, and the script VM where it says so): type aliases in the
script VM too, the same refusals at the same line ([Data Types](Data-Types-and-Variables#type-aliases));
`AlignOf<T>()`, and `SizeOf`/`AlignOf` as array sizes directly ([Data Types](Data-Types-and-Variables#sizes)); text
constants, `const string_view NAME = "text"` ([Data Types](Data-Types-and-Variables#constants)); a generic function
with its type arguments as a function value (`Twice<long>`), a public function of another module as a value
(`lib.F`), and type arguments worked out from where the result goes (`long x = Make()`)
([Functions and Control Flow](Functions-and-Control-Flow#generic-functions)). **Planned**, not started: methods
as values; the VM side of `AlignOf` (constant arrays inside functions, a generic as a value worked out from the
function type it goes to, build values as values and `-D` came on 2026-12-10, design notes 155 to 157).

**Types and compile time in the script VM (2026-12-10, design notes 153 to 158)**, `okayscript script`, checked by
running the same programs through both sides (`tests/both/`): generic functions, generic structs and classes, methods
with their own type parameters and the built-in constraints, with the native refusals at the same line (design note
153; [Functions and Control Flow](Functions-and-Control-Flow#generic-functions)); enums whose cases carry values,
taken apart by `match`, and `E.Count`, `E.Cases()`, `E.FromValue(n)` and `T[E]` arrays (design note 154;
[Structures and Objects](Structures-and-Objects#enums-with-data)); `const assert`, constant arrays and constants
that hold only values known while compiling, and constant arrays inside functions on both sides (design note 155;
[Data Types](Data-Types-and-Variables#constant-arrays)); interfaces in the VM, and natively a generic function given
where a function type is wanted takes its type arguments from it (design note 156;
[Structures and Objects](Structures-and-Objects#interfaces)); `os` and `arch` as values, `-D NAME=VALUE` build flags
and `when` on a file's `const bool` flags, and `when` in the VM (design note 157;
[when](Functions-and-Control-Flow#when-choices-made-while-compiling)).

**Web back end (2026-12-12, branch `local/okayscript-web`, not merged; `docs/design/okayscript_web.md`).** Done on
the branch: `okay.http`'s web modules ([Standard Library Reference](Standard-Library-Reference#okayhttps-web-modules)):
query and form parsing, cookies, a router with middleware and JSON answers, rate limits, static files, Bearer and Basic
credentials, passwords stored as Argon2id strings and tokens compared in constant time (`okay.crypto`), sessions in
memory with secure random ids, the WebSocket protocol (server and client, the accept value from `okay.crypto`'s SHA-1, `wss://` included; idle sockets kept by `websocket.Hub` on one thread with okay.net's readiness poller: 300 clients in a test), and `okay.json.typescript` (TypeScript declarations of OkayScript message types, so a TypeScript front end
shares the back end's types); the Notes reference application (`examples/okayscript_web/notes/`); responses sent in pieces (`Connection.StartStream`, `WriteChunk`, `EndStream`, chunked coding) and Server-Sent Events (`okay.http.sse`); a threaded server (`router.ServeThreads`, worker threads with shared state in a `shareable class`); idle event streams kept with no thread each (`sse.Hub`: 1,000 browsers on 2 workers in a test run); HTML pages built as values and escaped (`okay.html`), used by the Notes application's server-made list page; a development server whose pages reload themselves when a file changes (`okay.http.dev`); file uploads and download names (`okay.http.multipart`); templates, components and CSS on `okay.html` (`Page.Insert`, `html.Style`), and hydration: the server's half (`Page.Mark`, `Page.State`) and the browser's on wasm32 (`okay.web.hydrate`, tested in headless Chromium); reactive state (`Page.Bind`, `Page.BindAttribute`, `hydrate.Patch` and `hydrate.Live`: only the elements bound to fields that changed are set) and client-side routing (`okay.web.route` with `okay.http.router`'s patterns through `okay.http.pattern`; `web.Path`, `web.Go`, `web.OnNavigate` and `data-okay-link` links), both merged (#1782), tested in headless Chromium only; keyed lists (`Page.KeyedList` on the server, `hydrate.Keyed` in the browser: only the items whose keys came, went or moved change, the rest stay the same elements; `hydrate.Build` makes a piece of an `okay.html` page in the browser), `okay.web.fetch` (okay.http's `Request` and `Response` sent through the browser's fetch) and the Notes front end rewritten in OkayScript for wasm32 (`examples/okayscript_web/notes/client.okay`; the TypeScript front end and its `contract.d.ts` deleted), **Experimental**, merged (#1785), tested in headless Chromium only; a WebSocket client, IndexedDB and canvas 2D in the browser (`okay.web.websocket`, `okay.web.indexeddb`, `okay.web.canvas`) and the web tooling (`--site`, `--package`, `--source-map`, `okayscript serve --app`), **Experimental**, on branch `claude/okayscript-web-9`, in review, tested in headless Chromium only; and validation rules declared on message fields (`okay.validate`: ranges, lengths, patterns, rules across fields; `router.Invalid`); `okayscript serve` (a folder with live reload, an OkayScript back end rebuilt and restarted on a change, `/api` forwarded to it). **Does OkayScript run
in a browser today? Partly:** game scripts run inside the engine's WebAssembly web player (the VM compiled with
Emscripten); compiled OkayScript has no WebAssembly target and no access to the page, so front ends are TypeScript, HTML
and CSS for now. **Planned**, in this order (stages W3 to W13 of the design record):  a WebAssembly
target in OkayCodegen (`okayscript build --target wasm`, another session); the browser's OS layer and async on its event
loop; JavaScript interop (values, object handles, promises as tasks); browser APIs (fetch, WebSocket, storage, timers,
canvas, WebGL); DOM bindings generated from the WHATWG WebIDL under our own names; reactive UI, components and
client-side routing; packaging with source maps. Then the TypeScript front end is replaced by OkayScript without changing
the back end.

**Contents**

- [Where things stand (2026-12-06)](#where-things-stand-2026-12-06)
- [The owner's syntax points: tracker](#the-owners-syntax-points-tracker)
- [Expressiveness rounds](#expressiveness-rounds)
- [The stages](#the-stages)
- [What the language still lacks (design note 23.2)](#what-the-language-still-lacks-design-note-232)
- [What merged most recently (2026-12-05 to 10)](#what-merged-most-recently-2026-12-05-to-10)
- [Coming next (not merged)](#coming-next-not-merged)
- [Tools](#tools)
- [Every kind of development (2026-12-12)](#every-kind-of-development-2026-12-12)
- [Planned and not started](#planned-and-not-started)
- [Decisions already taken](#decisions-already-taken)
- [Rules that decide what is built next](#rules-that-decide-what-is-built-next)
- [How this page is kept true](#how-this-page-is-kept-true)
- [Sources](#sources)

## Where things stand (2026-12-06)

- **Done:** the language for systems programs (sized numbers, structs, arrays, slices, pointers in `unsafe`, generics,
  interfaces with default bodies, bases and type parameters, `extend`, enums with data and `match`, closures,
  operators, default arguments, `do`-`while`, `when` blocks per OS and build kind, ownership with destructors, `Box`,
  `List`, `Map`, `string`, classes with reference counts and `weak`, typed errors with no gaps left, threads with race
  checks), the eight expressiveness rounds (expressions, generic maths, reflection, JSON and binary, interpolation and
  text, queries, structured threads, `defer` and C lists), `async`/`await` and events, a standard library for text,
  collections, maths, files, folders, processes, clocks, threads and networking (`okay.net`), three targets, C
  interop, an optimizer about even with `g++ -O2`, a language server, a VS Code extension and `okayscript migrate`.
- **Partly done:** real-hardware testing of ARM64 and Windows (a selected 36 programs), `okay.math` speed (about 2.1x
  the C library, goal 2x), self-hosting (the lexer only), debug information (lines and unwind tables, no variables),
  some borrow checks.
- **Planned:** an IOCP / io_uring backend for async I/O (awaiting sockets, files and programs works since 2026-12-06), a package
  manager (the debugger command, profiler, formatter, test runner and documentation tool are done), macOS and Windows on ARM, engine scripts compiled natively.
- **In the engine and releases:** since 2026-12-05 (#1581) the Windows releases carry the native compiler in
  `Tools\okayscript.exe`, so `okayscript build` works there; the engine's own build compiles some engine systems
  written in OkayScript (`cmake/OkayScriptSystems.cmake`). Game scripts still run on the script VM, which now runs
  `async` tasks once a frame (#1582). See [Scripts and Programs](Scripts-and-Programs).
- **Asked for by the owner on 2026-12-04:**
  - **C++-style type names: done on 2026-12-04** (**Implemented**, linux-x64, linux-arm64, windows-x64, and in the
    script VM). The types are `signed char`, `short`, `int`, `long`, `unsigned char`, `unsigned short`,
    `unsigned int`, `unsigned long`, `float`, `double`, `bool`, `char`, `string_view` and `string` (before: `i8` ...
    `u64`, `f32`, `f64`, `str`, `String`). The sizes stay fixed on every target (`long` is 64-bit everywhere), `char`
    stays one Unicode code point (32-bit, unsigned), and the old names are refused with OS2100, which names the new
    one. Source files were migrated by `scripts/okayscript_migrate_types.py`; generated code did not change. Function
    names that contain an old type name (`ParseI64`, `AsStr`, ...) are kept for now: the owner decides
    ([Standard Library Reference](Standard-Library-Reference#names-kept-for-now)); okay.math's `...F32` names went in
    round E2 (one generic name for every number type).
  - **Library modules named `okay.*`: done on 2026-12-05** (**Implemented**, all three targets; owner: "instead of
    std.core can we do okay.core, i dont want to use std"). The library's modules are `okay.core`, `okay.math`,
    `okay.os.cmdline` and so on, in the folder `okayscript/okay/`; `import std.math` (and `std.` in a `module` line, a
    type or an expression) is refused with OS2102, which names the new module. No alias is kept. Every file was
    migrated by step 3 of `scripts/okayscript_migrate_types.py`; the generated code did not change (only the names of
    the library's symbols, which carry the module name: `okay.core.PanicSite` for `std.core.PanicSite`).
  - **Familiar syntax:** `function Name(...) -> type`, `constructor`/`destructor`, `async`/`await` and events are
    **Implemented** in both the native compiler and the script VM (2026-12-05); `for i in a..b`,
    `repeat` (2026-12-08, design note 112) and objects made without `new` (`P(3)`) are in both since 2026-12-10 (design
    note 125), and so are `P { x = 1 }` and `with` (design note 127); list and map literals (`List<int> xs = [1, 2]`, `{"a": 1}`) and one set of List and Map methods (Add,
    Remove, RemoveAt, RemoveLast, Clear, Count, Contains, Find) mean the same in both since 2026-12-10 (design note
    126); the queries are in the native compiler only. The tracker below has each point.
  - **Visibility, named arguments and properties: done on 2026-12-05** (**Implemented**, all three targets and the
    script VM; tracker rows 3, 8 and 9 below; design note 75). Members are private to their type unless `public` or
    `internal`; `protected` is refused (no inheritance). Every file was migrated by step 9 of
    `scripts/okayscript_migrate_types.py` (`--visibility`), which asks the compiler (`okayscript check
    --visibility-list`) what each use needs.

## The owner's syntax points: tracker

The 15 points the owner asked for on 2026-12-04 (and point 16 of 2026-12-05), as they stand in the native compiler (module files, `okayscript
run`/`build`) and in the script VM (script files, `okayscript file.okay` and the engine), checked by running each one on
2026-12-04. **Implemented** means it runs, is tested and is on its wiki page; **Incomplete** means one side has it or a
part of it; **Planned** means neither side has it. A point moves to Implemented only when both sides have it, its tests
pass and the code that uses it is migrated. This table changes in the same change as the code.

| # | Point | Status | Native compiler | Script VM | Wiki page |
|---|---|---|---|---|---|
| 1 | `function Name(params) -> type` | **Implemented** (2026-12-05) | yes, the only form for functions, methods, interface methods, `extern "C"` declarations and generics; no `->` means no result; the result type first (`long F()`, `void F()`) is OS2101, `-> void` too; tests `run/function_syntax`, `bad/old_function_*`, `bad/old_method`, `bad/arrow_void` | yes: `function F(int a) -> int` converts the result as before, `function F(a)` (no `->`) returns what it is given (the VM is typed while it runs); `int F()`, `void F()` and `f() { }` are OS2101; tests in `okayscript/tests/test_parser.cpp`, `tests/okayscript_cli/old_function_form` | [Functions and Control Flow](Functions-and-Control-Flow#functions) |
| 2 | `constructor` / `destructor` | **Implemented** (2026-12-05) | yes: `constructor(params)` runs for `P(args)`, `destructor()` where `Cleanup` ran (same generated code); methods named `Init`/`Cleanup` are OS2101; tests `run/function_syntax`, `bad/ctor_*`, `bad/dtor_*` | yes: `constructor(params)` (one per number of values) runs for `new P(..)`; `destructor()` runs once the object's last reference has gone (when the call that held it returns, or when the top-level code ends; objects still referenced when the script stops, or held in a cycle, never run it); a constructor named like its class is OS2101; test `tests/okayscript_cli/constructor_destructor` | [Structures and Objects](Structures-and-Objects#constructor-making-a-value), [Memory Management](Memory-Management) |
| 3 | `public`/`private`/`protected`/`internal`, enforced | **Implemented** (2026-12-05) | yes, while compiling, on linux-x64, linux-arm64 and windows-x64: a member with no word is private to its type (its methods, constructor, destructor, accessors, lambdas in them, `extend` methods of its module; any value of the type), `internal` is its module (the library's `okay.*` modules count as one), `public` everyone; top-level names keep their rule (`public` or this module); constructors, struct literals, `with`, `P(a, b)` from the fields and `meta.Make` obey it, okay.meta sees only visible fields (a listed interface's default body is the type's own code, so json.Fields saves every field), a method implementing an interface must be `public`, completion hides what is not visible; `protected` is OS2191 (no inheritance); OS2190 to OS2192; the library, tests, engine ports and wiki moved with `okayscript_migrate_types.py --visibility` (`Map.Find` and a List's memory are no longer reachable); tests `run/visibility`, `bad/vis_*`, LSP | yes, while running: private is the class's own code (and the classes extending it), on any object of it (before: the same object only); `internal` the whole script file; a constructor is private unless written otherwise (before: always public); `private set` on an accessor is kept (before: ignored); `protected` is OS2191, a word on a destructor OS2192; tests `okayscript/tests/test_classes.cpp`, `tests/okayscript_cli/members` | [Structures and Objects](Structures-and-Objects#visibility-public-internal-private), [Language Reference](Language-Reference#visibility) |
| 4 | Objects made without a keyword (`P(3)`) | **Implemented** (2026-12-10) | yes: `P(3)` runs the constructor, `P(1, y: 2)` from the fields when there is none, `P { x = 1 }` | yes since 2026-12-10 (design note 125): `P(3)` runs the constructor; with none, `P(1, 2)` and `P(y: 2)` fill the fields (in order, then by name; a field with no starting value must be given; a private field is refused), the same messages' meaning, checked while running; `new P(3)` is still read (old scripts; `okayscript migrate` is to rewrite it, unification step 6); `P { x = 1 }` (no constructor run) and `v with { y = 2 }` since 2026-12-10 too (design note 127), checked while running (`with` on a class refused as natively, design note 132); in `okayscript script` a struct is copied where it is assigned, passed, returned or stored and a class shared, as natively (design note 129; the engine's scripts still share), and a parameter, a `foreach` name or a method without `ref this` cannot change a struct (OS2006, design note 134); tests `tests/both/agree/class_without_new`, `struct_literal_with`, `struct_value_copies`, `both/refuse/fields_*`, `with_on_class`, `struct_literal_*`, `with_unknown_field`, `okayscript/tests/test_classes.cpp` | [Structures and Objects](Structures-and-Objects) |
| 5 | `list<T>`/`map<K, V>`, literals, Add, Remove, RemoveAt, RemoveLast, Clear, Count, Contains, Find | **Implemented** (2026-12-10) | yes since 2026-12-10 (design note 126): `[a, b]` where a `List<T>` is wanted and `{k: v}` (a `Map<K, V>`, or the first entry's types) are filled in order, each item checked where it goes (OS2002); `List<T>` has `Add` (= `Push`), `RemoveLast` (= `Pop`), `Remove(x)`, `Contains(x)`, `RemoveAt`, `Clear`; `Map<K, V>` has `Add` (only when missing), `Contains` (= `Has`), `Clear`, `Set`, `Get`, `Remove`; `Count()`/`Count(f)` and `Find(f)` are the queries CountOf and FindFirst (`Count()` of a List or Map is `Length()`); tests `tests/both/agree/list_literal_methods`, `map_literal_methods` | yes: the same literals and names; since 2026-12-10 also `RemoveLast`, `Length()`, `Set`/`Get`/`Has`/`Contains` on maps, `List<T>()` and `Map<K, V>()` without `new`, `RemoveAt` gives the item, `Count()` is an `unsigned long`; `List<int> xs = ..` keeps the item type, so what goes in is converted and checked (an error at that line), and since design note 131 so do a parameter or field written `List<T>`/`Map<K, V>` and `List<T>()`, and another item type is refused; the native panics (index out of bounds, `RemoveLast` on an empty List, a missing key read); still different: `var xs = [1, 2]` is a list here and a fixed array natively, `m[k] = v` adds a missing key here (natively a panic), `xs.Find(f)` is a `T?` here too since design note 135 (prints `Has(x)` or `None`; `is None`; `?? other` keeps a found 0); a variable given a new list later, a lambda parameter and a static field keep their item types (135); tests `both/agree/find_coalesce`, `typed_items_params_fields`, `both/refuse/list_*`, `map_set_wrong_type`, `param_list_wrong_items`, `field_list_*`, `new_list_add_wrong_type`, `both/panic/list_*`, `map_missing_key`, `field_list_item_overflow` | [Arrays and Collections](Arrays-and-Collections#list-and-map-literals), [Standard Library Reference](Standard-Library-Reference#okaycollections-prelude) |
| 6 | `repeat N`, `repeat until`, `for i in a..b` | **Implemented** (2026-12-10) | yes: `for i in a..b` (round E6); `repeat N { }` (N worked out once, none for zero or less) and `repeat { } until (c)` (the block first; stops when `c` is true) since 2026-12-08 (design note 112), made into the `for i in 0..N` and `do`-`while` loops; tests `run/repeat_loops`, `bad/repeat_*` | yes since 2026-12-10 (design note 125): the same `for i in a..b`, `foreach (i in a..b)`, `repeat N { }` and `repeat { } until (c)`, with the native rules (b worked out once and first; the ends one whole-number type, an int when both are literals; `i` read only; the same rule for when `repeat` is a loop); a wrong type or a float end is found while running, at the same line; a range anywhere else is refused with its line and column; tests `tests/both/agree/for_range`, `repeat_loops`, `both/refuse/range_*`, `repeat_no_until`, `tests/okayscript_cli/range_loop`, `repeat_loop` | [Functions and Control Flow](Functions-and-Control-Flow#repeat) |
| 7 | Default parameters | **Implemented** | yes | yes | [Functions and Control Flow](Functions-and-Control-Flow) |
| 8 | Named arguments | **Implemented** (2026-12-05) | yes: `F(1, height: 4)` after the positional ones, any order, defaults fill the rest (also in the middle); functions, methods, constructors, generic functions, interface methods, `P(w: 3, h: 4)` from the fields; the call becomes the positional one (the same IR: `same_code/named_args`); OS2193 unknown name, OS2194 twice, OS2195 positional after named, OS2196 a required one left out or names for a function value or built-in, OS2197 named arguments that call something written out of order; tests `run/named_args`, `bad/named_*` | yes (`F(1, b: 5)`, checked while running); `new P(y: 4, x: 1)` too since 2026-12-05, and a constructor with default values takes fewer values (as native); tests `test_classes.cpp`, `tests/okayscript_cli/members` | [Functions and Control Flow](Functions-and-Control-Flow#named-arguments) |
| 9 | Properties with `get`/`set` | **Implemented** (2026-12-05) | yes: `T Name { get { .. } set { .. } }`, `get => value`, read only or set only, computed, in structs, classes and generic structs; written alone inside methods; `x.P += v`, `x.P++`; an accessor may be less visible than its property (`private set`); each use is a call of the accessor (methods `get_Name` and `set_Name`, the names the script VM gives them), the same IR as the method call: `same_code/properties`; OS2198 (no set/get, `ref`, `()`, `+=` on code that calls), OS2199 (no accessor, `{ get; set; }`, `set =>`, twice, a field's or method's name); not in interfaces yet; tests `run/properties`, `bad/prop_*`, `panic/property_get_panic` | yes, the same form (it was there); since 2026-12-05 written alone inside methods (before: it made a global), `private set` kept; tests `test_classes.cpp`, `tests/okayscript_cli/members` | [Structures and Objects](Structures-and-Objects#properties-get-and-set) |
| 10 | `async`/`await` with a real scheduler | **Implemented** | yes: `async function`, `Task<T>`/`TaskThrows<T,E>`, `await`, timers on the okay.async worker pool (OS2200-2209; tests run/async_*, bad/async_*) | yes: own cooperative scheduler, `delay`/`wait`/`done`, Op::Await; the engine runs a script's tasks once a frame, after `on_update`, and `delay` counts game time (2026-12-05, #1582; design note 74; example scene `examples/okayscript_async/hopper.okayscene`) | [Multithreading and Async](Multithreading-and-Async) |
| 11 | Events: `event`, `emit`, subscribe/unsubscribe | **Implemented** | yes: okay.core `Event<F>`, `event`/`emit`/`+=`/`-=`/`Cancel`, handlers in the order added, safe removal during an emit (OS2220-2224) | yes: `emit`, safe removal during an emit, `-=` removes the most recent equal handler | [Structures and Objects](Structures-and-Objects) |
| 12 | Consistent naming | **Incomplete** | a PascalCase habit, not enforced; `print`, `.length`, `string` are lowercase | the engine's script API is snake_case; `len()`, `Count` | [Language Reference](Language-Reference), [Standard Library Reference](Standard-Library-Reference) |
| 13 | One syntax for native and VM | **Incomplete** (step 1 of 5: one lexer, 2026-12-05, #1576) | module files; reads with the one shared lexer | its own parser; since 2026-12-04 it refuses a module file at the `module` line instead of running it with float numbers (it printed `5000000000` for `5000000000 + 1`); since 2026-12-08 `okayscript script` refuses, with a line and column, a name nothing declared (it read as 0, so `return try Div(a, 0)` returned 0 without calling Div), an unknown escape such as `\q` (as natively, OS1001), a `ref` parameter (it was ignored), a function's name as a value and `import name`; it reads `\r \0 \' \u{..}` as natively; since 2026-12-08 (step 4 of the unification, `LANGUAGE_COMPLETENESS.md`) numbers (exponents, hex, binary, malformed numbers), escapes and character literals are read once, by the shared lexer, for both; and (step 5) `okayscript script` has the native compiler's numbers: typed whole numbers of each width, `double` and `float`, `char` as a code point, `x as T`, the native division, overflow, divide-by-zero and shift panics (exit code 70) and float printing (the engine's game scripts keep 32-bit floats: the owner's decision); since 2026-12-10 (design note 125) `for i in a..b`, `repeat` and `P(..)` without `new` read the same in the VM (owner points 4 and 6), list and map literals and their methods (design note 126), `P { x = 1 }` and `with` (127), and `switch` has no fall-through in `okayscript script` (128; the engine's scripts too since design note 136); a struct is a value in `okayscript script`, copied where it is kept (129); a number is never null there, so `xs.Find(f) ?? other` keeps a found 0 (130); a `List<T>` parameter or field and `List<T>()` keep and check the item type (131); `with` on a class is refused (132); a parameter, a `foreach` name and a method without `ref this` cannot change a struct (134); `Find` gives a `T?`, and reassigned lists, lambda parameters and static fields keep their item types (135); bit assignments `<<= >>= &= |= ^=` and named loops (`break rows`) read and run the same (137); `T?` variables, parameters, fields and results, `None`, `is Has(v)` and `match` (statement and value, the same coverage checks) (138); `ref` parameters and `F(ref x)`, and List and Map parameters read only without `ref` (139); a program's own variable named like a VM library function (`var sum = ..`) is the one called (140); an unknown loop name is refused before the script runs (141); an enum's case prints its name, and `+% -% *%` (also `+%=`) wrap (142); `if` as a value, `defer`, `panic("..")`, and `as` refuses text (143); a block is a scope and no name hides another (OS2004, OS2001 after the block), checked before the script runs (144); a variable with no value is set before it is read (OS2007) (145); a `T?` used as its item, a `ref` argument's type and a float beside `+%` are refused before the script runs where the declarations say so, `Has(x) == y` compares the item, two `ref`s to one List item panic, and `defer` has OS2183, OS2185, OS2186 and runs in a `switch` case (146); numbers of two kinds mixed, `1 < 2 < 3`, a number as a condition and one function name twice are refused before the script runs where the declarations say so (147); the reader also knows the type of a call of the file's function or method, a field, a `var`'s value and `as`, so the same mixes, a `char` beside a number, a value given to a variable, a field, a parameter or a `return` of another type, `x += 2.5` for a whole-number `x` and a `var` given a value of another type are refused before the script runs (OS2012, OS2002; the first steps of the one checker, design note 190); `print(a, b)`, `for x in xs`, the operator methods `Plus` .. `Compare` and `return n` as the exit code read the same on both sides (191); a bare `{ .. }` block, `List<T?>`, and `defer`'s checks of moves and of pattern names that point into a struct (OS2185, OS2186), `match` on a struct refused and a function reading a variable of an ended top-level block refused (192); `as string` and `as bool` from a number, `int(x)` with a value, an enum's case in arithmetic or order, and a function-type parameter read as natively (193); the engine's VM still reads an unset name as 0 (tests `okayscript/tests/test_errors.cpp`) | [Compiler Architecture](Compiler-Architecture), [Compiler Commands and Options](Compiler-Commands-and-Options) |
| 14 | Migration of everything, with a tool | **Incomplete** | Implemented (2026-12-05): `okayscript migrate <project folder>` upgrades a project (.okay files and the scripts in scenes and prefabs: type names, declarations, `std.` to `okay.`, wrapping calls, okay.math F32 names, appends and loops in module files), with a dry-run report by default, a backup before `--apply`, idempotent runs, and refusal of files it does not understand or whose output the parser or the native compiler would not accept; the rules are one data file (`okayscript/src/MigrateRules.inc`) shared with `scripts/okayscript_migrate_types.py`, checked byte for byte; the editor offers the upgrade when such a project opens (File > Project Upgrade... > Upgrade scripts); example `examples/okayscript_old_project`. Its step 9 (the `public` visibility words, from the compiler's `check --visibility-list`, as the script's `--visibility` step) runs in the native compiler's `okayscript` only. Not yet: top-level programs (step 6), Markdown and C++-string files (script only) | the same tool (script files: C#-style functions, `name(..) { }`, constructors named like their class); projects outside the repository are not migrated | [C++ to OkayScript Migration Guide](Cpp-to-OkayScript-Migration-Guide), [Compiler Commands and Options](Compiler-Commands-and-Options) |
| 15 | Tests for each point and this tracker | **Incomplete** | test folders `run/`, `bad/`, `panic/`, the benchmark check, the wiki example runner; since 2026-12-08 `tests/both/`, programs run both ways (118 must print the same, 48 both refuse at the same line, 21 both panic with the same message, 4 native-only ones the VM must refuse) | VM tests in `okayscript/tests` and `tests/okayscript_cli`; the same `tests/both/` | this page, [Scripts and Programs](Scripts-and-Programs#one-language-later) |
| 16 | No mandatory `main` or `module`; the command picks native or VM (`build`, `run`, `check`, `script`) | **Implemented** (2026-12-05) | yes: a program file (no `module` line) runs its top-level statements in written order, declarations mixed in; top-level variables are locals of the made `main` (a function using one is OS2112); `return n` is the exit code; `throw` at the top level; explicit `main` optional (with statements: OS2110); a module file holds declarations only (OS2111), so an import runs nothing (an imported file without `module`: OS1003); `--emit obj` with statements is OS2113; the same machine code as `module` + `main` (tests `zero_cost/`); tests `run/toplevel_*`, `panic/toplevel_*`, `bad/toplevel_*`, `bad/module_statement`, `bad/import_no_module_line`, `tests/commands.sh`, LSP tests | `okayscript script f.okay` runs the VM (the bare `okayscript f.okay` still does); the VM already ran top-level code, then `main()` if defined; in the engine its top-level variables are globals and its numbers floats, so the same text can print differently (documented); `okayscript script` has the native numbers and, since 2026-12-12, OS2112 for a top-level variable used in a function (design note 237); tests `tests/okayscript_cli/script_*` | [Language Reference](Language-Reference#program-files), [Getting Started](Getting-Started), [Compiler Commands and Options](Compiler-Commands-and-Options#one-program-two-ways-to-run) |

Fixed on 2026-12-04 while checking these points (no new syntax): the script VM refuses a module file; `repeat ...`,
`a..b`, `constructor(...)`/`destructor()`, numbers such as `1.2.3`, `1e5`, `0x10` and `1_000` (read before as `1.2`,
`1`, `0`, `1`) and a number, a string or a `{` straight after a statement on its line are refused with their line and
column instead of running wrongly; and on linux-x64 a stack overflow is a panic with a message (exit code 70) instead of
a bare SIGSEGV ([Memory Management](Memory-Management#what-panics); not yet on linux-arm64 and windows-x64).

## Expressiveness rounds

The owner asked on 2026-12-05 for about half the code of C++, C# or Rust for the same work, with static types, native
speed, memory safety and explicit control kept. The plan (eight rounds, E1 to E8) has the compiler and the library do
the repeated work. Each round is marked done here only when it runs on all three targets, is tested, is used in the
existing code and its counts are measured (lines and tokens of real programs, counted the same way before and after:
non-blank, non-comment lines; tokens are names, numbers, strings and operators, not brackets or commas). Every round
keeps the benchmark check at or below its baseline (CLAUDE.md rule 2b).

| Round | What | State | Measured |
|---|---|---|---|
| E1 Expressions | `if` and `match` as values, `throw` as a value, range patterns; `T` into `T?`, `None`, `??`, `?.`, `is Has(v)` in conditions; structs made from their fields and `with`; `catch return/continue/break`, `Case(from E e)`; `+% -% *%` (replacing `math.Wrapping*`); ASCII literals as bytes and the widening shift | **Implemented** 2026-12-05, native compiler, linux-x64, linux-arm64, windows-x64; in the script VM since 2026-12-10: `if` and `match` as values, range patterns, `T` into `T?`, `None`, `??`, `?.`, `is Has(v)`, structs from their fields and `with`, `+% -% *%` (design notes 127, 138, 142, 143); not yet `throw` as a value, `catch return` | `engine/math/vec3.okay` 124 to 90 lines (974 to 900 tokens, C glue not counted); `scene_bench.okay` 115 to 93 (469 to 433); the self-hosted lexer's Ident, OrEq and Operator 128 to 77 (620 to 445); `okay/math.okay` 1,234 to 1,129 lines; `map_bench`, `string_bench`, `thread_sum` the same lines, 8, 2 and 1 tokens fewer. Benchmarks: all counts the same, scene_bench 0.47% fewer instructions |
| E2 Generic maths | the constraints the built-in types meet (`Ordered`, `math.Number`, `math.Integer`, `math.Floating`), a choice by type (`when T == float`), `Self`; one generic okay.math (`math.Abs(x)` for every number type; 28 `...F32` functions and 5 `..._F32` constants refused with OS2120); `<` and `Compare` on text | **Implemented** 2026-12-05, native compiler, linux-x64, linux-arm64, windows-x64; not in the script VM | the generic functions compile to the same machine code as the separate ones (x86-64 code and the IR of all 40 okay.math functions of a test program the same on three targets); results bit for bit the same on 55 of 56 functions over run_math's inputs (float Clamp: only a signaling NaN, no longer quieted); `engine/math/vec3.okay` 90 to 89 lines (900 to 884 tokens), `engine/math/noise.okay` 307 to 297 (2,489 to 2,466), c2's `bounds.okay` 173 to 168 (1,426 to 1,410; tool run on a copy); the library `okay/math.okay` grew 1,129 to 1,181 lines; executables that use okay.math smaller (196,272 to 168,232 bytes for the test program). Benchmarks: all counts the same |
| E3 Reflection | attributes (`@packed`, `@align(n)`, `attribute name`); `okay.meta` (`when foreach` over a type's fields or an enum's cases, unrolled while compiling; `meta.Make`, `meta.All`, `TypeName`, `Count`, `Has`); okay.core's Equality, Hashing, Ordered (E2's interface, one name kept: it got a default body), Copying and Text made field by field; `==`, Hash, Compare, Copy and print on enums with values, `T?`, arrays, List and Map; `math.Fieldwise<T>`; `e.Name()`, `E.Count`, `E.Cases()`, `E.FromValue(n)`, `T[E]` arrays; `const` from a call run while compiling, with match, enums, methods, List and string inside | **Implemented** 2026-12-05, native compiler, linux-x64, linux-arm64, windows-x64; not in the script VM | the struct-key program (plan section 2.2) 86 to 17 lines (400 to 117 tokens; its C++ is 43 / 282); the made Equals, Hash, Compare, Copy and AppendText of three test structs: the same IR as hand-written ones on all three targets for 15 of 16 (the 16th: the made one is one instruction shorter) and the same x86-64 instructions for 15 (11 byte for byte; 4 differ only in the stack frame's size); vec3's operators through Fieldwise the same x86-64 code and IR as before; `engine/math/vec3.okay` 89 to 82 lines (884 to 735 tokens, C glue not counted), `engine/math/bounds.okay` 168 to 155 (1,408 to 1,112), `engine/core/base64.okay` 163 to 159 (1,144 to 1,141; its tables made while compiling, no first-call check); the ten programs with a C++ original 1,053 to 910 lines (6,643 to 5,912 tokens; C++ 889 / 7,064); the library grew (`okay/core.okay` 1,078 to 1,270 lines, `collections.okay` 426 to 547). New `derive_bench` (Map of struct keys and Sort): 0.66x the C++ time. Benchmarks: all counts the same as before the round (raster_bench +0.93% over its stored count already at the round's start) |
| E4 Serialization | `okay.json` (`json.Fields`, `json.Write`, `json.Read<T>` with line, column and place in the error; `@json("key")`, `skip`, `required`, `strict`, `names`) and `okay.binary` (`binary.Fields`, our own versioned little-endian form, every length checked against the bytes left), made field by field while compiling; one JSON reader for the library (okay.dynamic's `ParseJson` reads with it); `when T == List`, `T == enum`, `T : I` (round E2's choice by type, extended); `meta.Refuse`, `f.HasText`, `f.TextArgument`, `meta.Count` as an array size; attributes that list their words; `@zeroable` (string) | **Implemented** 2026-12-05, native compiler, linux-x64, linux-arm64, windows-x64; not in the script VM | the plan's Cookie save and load (CookieStore::ToJson/FromJson) 92 to 30 lines (477 to 185 tokens; its C++ is 54 / 554; the plan's 18 needs E6's queries), same output; new `json_typed_bench` (json_bench's 300 KB document read into typed values and written back 30 times): 0.127 s, 1.40x the C++ (engine Json.hpp tree read into the same structs by hand) and 1.47x faster than the dynamic path (0.187 s); reading alone 59 M instructions a round against 92 M for ParseJson. Fuzzed: 2,000,000 damaged and random inputs (debug and release, three seeds) read with no panic and every round trip equal; c2's reader panicked on `tr€` (a slice that cut a character), fixed. Benchmarks: every count the same as the round's base commit, json_bench -0.35% |
| E5 Text | interpolation `$"..{x}..{v:x16}"` with our own marks (x X + 0 width .N); okay.text's text tools as methods of string_view and string (Find, Contains, Trim, Split/Lines in `foreach` with no copies, Replace, Repeat, ToUpper, ParseLong/ParseDouble/ParseHex); `List.Join`; `foreach` over a struct with `Next()`; `okay.hash` (one FNV-1a, the Map hashes, Mix); the view rule (OS2155-OS2158); a `string` read as a `string_view` | **Implemented** 2026-12-05, native compiler, linux-x64, linux-arm64, windows-x64; the script VM keeps its own `format` | interpolation compiles to the same `--release --ir` as the appends by hand on all three targets (`tests/same_code/interp_append`); the view rule refuses 25 kinds of misuse (`tests/bad/view_*`) and found one real ordering hazard in the JSON reader; string_bench 37 to 23 lines (189 to 106 tokens), engine.core.rng 174 to 138, 4 FNV-1a copies to 1, the migration tool joined 41 append runs (140 lines to 41); new `text_bench` (Split, Trim, Join, Replace on a 20,000-record text) 1.65x the C++ (std::string_view, memchr); string_bench 0.85x the C++; benchmarks: string_bench -2.32%, json_bench -2.93%, json_typed_bench -0.56% instructions, every other count the same |
| E6 Queries | queries on List, arrays, slices, Map, text, ranges, `Iterate` and walks with `Next()` (Keep, Convert, Indexed, First, After, Reversed, Paired; Total, Combine, CountOf, Any, All, FindFirst, IndexOf, Smallest/Largest(By), ToList, Sorted(By), Unique, Grouped, Joined), compiled into the hand-written loop; a copy of a generic per lambda (called directly, inlined) and `F: (T) => R` type parameters; methods with their own type parameters; `extend List<T>`; interfaces with several bases; `foreach` over List and Map, `foreach (ref x in ..)`; `for i in a..b`; `ref` locals; tuples `(T, U)` and `var (a, b) = ..`; slices as struct fields and results, `List.Items()` | **Implemented** 2026-12-05, native compiler, linux-x64, linux-arm64, windows-x64; not in the script VM | the IR of eight queries (filters, counts, ranges, Any, ToList, Indexed, a foreach over Keep+Convert, a Map) the same as the loops written by hand (`tests/same_code/queries`); dispatch_bench (lambdas given to a function) 121.3 M to 77.1 M executed instructions (-36.5%); new query_bench (10,000,000 numbers: filters, counts, totals, Any, a generic given a lambda, Grouped) 0.437 s against 0.331 s for the C++ (1.32x) and the time of the same loops written by hand; `run_compare.sh` geometric mean 1.07 over 18 benchmarks; the migration tool (`--loops`) turned 13 index loops into foreach and 192 into ranges in 83 files; signed division by a constant is a multiply on x86-64; every other benchmark count the same (lexer_bench -0.10%); thread_sum and map_bench rewritten with ranges and a foreach (tokens 271 to 255, 254 to 219) |
| E7 Threads | structured threads: `thread.Gather(n, (i) => ..)` (results in order), `thread.Each(count, parts, (first, end) => ..)` (replaces ParallelFor and its job struct), `thread.Scope((s) => { s.Start(() => ..) })`; lambdas read the caller's locals in place, checked (read only OS2171, Shareable OS2172, a Scope's own locals OS2173); a lambda that throws makes the call throw the first error in task order once all ended (OS2174); `spawn () => ..` with copies of what it uses | **Implemented** 2026-12-05, native compiler, linux-x64, linux-arm64, windows-x64; not in the script VM | thread_sum rewritten with Gather and queries: 44 to 30 lines (255 to 182 tokens; the C++ is 34 / 277), 0.150 s against 0.199 s before and 0.160 s for the C++, 15% fewer executed instructions; new thread_scope_bench (3,000 rounds of Gather and Scope, against std::thread) 1.2x to 1.4x the C++ (each task is a new thread); every other benchmark count the same; `run_compare.sh` geometric mean 1.04 over 19 benchmarks; 26 refusal tests and 6 run tests; the thread stress test (22 programs, 100 runs each on three targets) 0 failures, after it found a Scope task's captures in a frame that had ended (fixed) |
| E8 Interop and safety | `export "C"` lists (`export "C" "okay_vec3_" { add = Vec3.Plus, dot = Dot }`: one C function per entry; `ref this` and `ref` parameters as pointers, slices as a pointer and a count, a null pointer a panic that names the function and parameter; OS2180, OS2181); the safe forms that replace the ports' pointer code (slices, `ref`, `math.Bits`, the lists; okay.core's `Utf8DecodeAt`/`Utf8EncodeAt`, a slice `hash.Fnv1aBytes`); `defer stmt` (at every way out of its block, latest first; OS2183 to OS2186); four library functions that took pointers without being `unsafe` (`Utf8Decode`, `PanicSite`, `MainError`, `ClassLeakCheck`) now are. Slices as struct fields and results came with E6 | **Implemented** 2026-12-05, native compiler, linux-x64, linux-arm64, windows-x64 (`defer` also while compiling); not in the script VM | the seven engine ports only the comparison programs link (vec3, bounds, noise, rng, utf8, base64, checksum): lines inside `unsafe` 457 to 61 (what stays: four hot loops that check the room once and go through the slice's pointer, `s.Data()`, so the ports keep their speed; two `string_view` adapters; a timing loop), `unsafe` blocks 51 to 7, unsafe functions 27 to 0, whole files 1,285 to 1,218 lines (9,744 to 8,269 tokens), results bit for bit the same as the C++ on every comparison, the comparison programs' timings the same as before; the list's functions the same `--release --ir` as wrappers written by hand with the same null checks, and the safe forms the same IR as the unsafe code they replace, on all three targets (`tests/same_code/export_list`, `safe_forms`); the library's lines inside `unsafe` 2,766 to 2,760; inflate, deflate, brotli and png_filter (engine-linked, 2,273 lines inside `unsafe`) not moved. Benchmarks: every count +0.00%; 28 refusal tests (13 `defer`, 15 lists), 4 run and 3 panic tests, 2 same_code pairs, an interop program |

**The eight rounds against the plan's target** (the ten programs of the plan with a C++ original; code lines / tokens,
counted by the plan's script; ports without their C interface and benchmark entry points; after-E8 programs compiled
and run with the same output as before):

| Program | C++ | OkayScript before E1 | after E8 | after E8 / C++ (lines) |
|---|---|---|---|---|
| `engine/math/vec3.okay` | 143 / 1,442 | 124 / 912 | 71 / 704 | 0.50 |
| `engine/math/bounds.okay` | 102 / 762 | 173 / 1,388 | 155 / 1,106 | 1.52 |
| `engine/core/rng.okay` | 137 / 1,114 | 174 / 1,159 | 143 / 933 | 1.04 |
| `engine/core/base64.okay` | 126 / 1,158 | 163 / 1,128 | 175 / 1,205 | 1.39 |
| struct keys (assetkey) | 43 / 282 | 86 / 400 | 17 / 117 | 0.40 |
| cookies save and load | 54 / 554 | 92 / 477 | 19 / 129 | 0.35 |
| `scene_bench` | 168 / 961 | 115 / 466 | 93 / 433 | 0.55 |
| `thread_sum` | 34 / 277 | 44 / 268 | 30 / 182 | 0.88 |
| `string_bench` | 33 / 213 | 37 / 189 | 23 / 106 | 0.70 |
| `map_bench` | 49 / 301 | 57 / 260 | 57 / 219 | 1.16 |
| **Total** | **889 / 7,064** | **1,065 / 6,647** | **783 / 5,134** | **0.88** (tokens 0.73) |

The plan's target was 557 lines / 3,791 tokens (0.63x the C++ lines, 0.52x of OkayScript before E1); after the eight
rounds the ten programs are 0.74x of before E1 in lines (0.77x in tokens) and 0.88x the C++ (0.73x in tokens). Met
for the programs made of types, data and collections (struct keys 0.40x the C++, cookies 0.35x, vec3 0.50x, scene
0.55x); not met for the bit-level ports (bounds, base64, rng; base64 grew in E8 by its checked fast paths) and map_bench, which was not rewritten with the views the
plan sketched (its `Keys(n)` walk). The plan's sketches counted features as they were drawn, not as compiled; the
numbers here are of programs that compile and run.


Details of E1: [Functions and Control Flow](Functions-and-Control-Flow#if-and-match-as-values),
[Data Types and Variables](Data-Types-and-Variables#shorter-optionals),
[Structures and Objects](Structures-and-Objects#made-from-the-fields-and-with), design note section 64. Details of E2:
[Language Reference](Language-Reference#generics-and-constraints),
[Standard Library Reference](Standard-Library-Reference#okaymath), design note section 66. Details of E3:
[Structures and Objects](Structures-and-Objects#made-from-the-fields-equality-hashing-ordered-copying-text),
[Standard Library Reference](Standard-Library-Reference#okaymeta), [Language Reference](Language-Reference#attributes),
[Data Types and Variables](Data-Types-and-Variables#starting-values-computed-while-compiling), design note section 67.
Not done in E3: the script VM; `Fieldwise.Zero()` and `All(s)` (the language has no static methods: `V()` is the zero
value); field visibility (meta sees every field, as every module does today); a choice by type inside an interface's
default body. Details of E4: [Standard Library Reference](Standard-Library-Reference#okayjson) (okay.json, okay.binary),
[Structures and Objects](Structures-and-Objects#saving-and-loading-json-and-binary-from-the-fields),
[Language Reference](Language-Reference#a-choice-by-type), design note section 68. Not done in E4: the script VM; JSON
with spaces and new lines; a check while compiling that two fields' JSON keys differ. Details of E5: [Language
Reference](Language-Reference#interpolated-strings), [Standard Library Reference](Standard-Library-Reference#okaytext-prelude)
and [okay.hash](Standard-Library-Reference#okayhash), [Memory Management](Memory-Management#views-of-strings), design
note section 69. Not done in E5: the script VM; the view rule for array slices (`T[]`); a lifetime per parameter (a call
that returns a view is taken to look into everything it was given); Unicode case and spaces.

## The stages

The plan has 16 stages (0 to 15), each with an exit test that must pass before it counts as done (design note 11).

| # | Stage | Status | Finished | What is missing |
|---|---|---|---|---|
| 0 | Inspection and design | **Done** | 2026-12-02 | |
| 1 | OkayCodegen: the back end taken out of okay-cc and shared | **Done** | 2026-12-02 (section 14) | |
| 2 | First native programs (numbers, structs, functions, `unsafe`, system calls, static ELF) | **Done** | 2026-12-02 (section 15) | |
| 3 | Control flow, arrays and slices, panics with stack traces, floats, `char`, `string_view`, imports | **Done** | 2026-12-02 (sections 16, 19) | |
| 4 | Generics, interfaces, enums with data, `match`, optional `T?` | **Done** | 2026-12-02/03 (sections 22, 29, 47); `??`, `?.` in round E1, `extend List<T>`, several bases and methods with their own type parameters in round E6 (2026-12-05); `const` type parameters and constraints on an interface's own type parameters on 2026-12-10 (design note 122); `bool` and `char` ones, defaults and `when N == 4` the same day (design note 123); both merged as #1714 | template specialization (not planned) |
| 5 | Ownership and the heap: moves, `own`/`ref`, destructors (then `Cleanup` methods), `Box`, `List`, `Map`, `string` | **Done**, with gaps | 2026-12-02 (section 22) | a `string_view` taken from a `string` is borrow-checked since round E5 (the view rule); partial moves out of structs are refused, not tracked |
| 6 | Typed errors | **Done** | 2026-12-03/04 (sections 35, 49 to 54) | none: interface methods, lambdas, `main`, `ref` results, errors of any size and errors that own something were the last gaps (closed 2026-12-04) |
| 7 | Standard library I: text, files, folders, processes, clocks; `class` and `weak` | **Done**, with gaps | 2026-12-03 (sections 27, 28, 38); `okay.io`, seek, environment changes, a working folder 2026-12-06 (section 119); characters and ASCII classes, `okay.random`, `Set`, `Deque`, stable sort, binary search, `fs.Copy`, temporary files and folders, path helpers, `fs.Walk`, Channel time limits, `io.PrintError` 2026-12-08 (section 115); UTC dates and ISO 8601 text (`okay.time`), `okay.base64` and `okay.checksum` (CRC-32, Adler-32; both moved from the engine ports) 2026-12-09 (section 120, merged as #1707); `File.Truncate` and `File.Sync`, regular expressions (`okay.regex`, linear time) 2026-12-09 (section 121, merged as #1710); `math.Expm1`, `Log1p`, `Sinh`, `Cosh`, `Tanh`, `Asinh`, `Acosh`, `Atanh`, `Cbrt`, `Ldexp`, `Frexp`, `NextAfter` and `os.SetCurrentDir` 2026-12-10 (sections 170, 171); command-line options (`okay.os.cmdline.CommandLine`, moved from the engine port), `okay.csv`, `okay.ini`, `okay.log`, set algebra and binary search by an order, hex and percent-encoding in `okay.text`, `math.Fma` 2026-12-10 (sections 172 to 177) | time zones and local time (no time-zone database, rule 19a); permissions and symbolic links (28.5); TOML and XML readers (section 173); a cycle collector (not planned) |
| 8 | Windows x64 | **Done in our stand-ins; partly on real Windows** | 2026-12-02/03 (sections 17, 20, 28, 33) | the exit test asks for the whole test set on Windows CI: 36 programs and 11 interop programs run there today |
| 9 | C interop and libraries | **Done for objects** | 2026-12-02/03 (sections 21, 33, 37, 40, 41, 42) | `okayscript build --lib`/`--shared` options (a shared library is linked by g++ from our objects today); loading a dynamic library at run time and COM-style calls (23.2 row 17) |
| 10 | Threads | **Done** | 2026-12-03 (section 30); `Once`, `WaitGroup`, `Condition`, read-write locks, timed waits, thread pools 2026-12-06 (section 119); `sync.Select` (wait on several channels at once, a time limit, a default branch) 2026-12-09 (section 120, merged as #1707) | select cases that send; ready cases taken in turn (the first written wins); spawning a method; a Mutex passed as a plain parameter is copied (not refused) |
| 11 | Optimizer | **Done for the speed target** | 2026-12-02/03 (sections 25, 26, 32, 39, 45) | (round F1, #1575: conditional moves and loop versioning for bounds checks; round I1, #1579: devirtualization, inlining, calls run while compiling) specialization for function values, struct results in registers, AArch64 division by a constant and addressing modes; the IR stays non-SSA (decided, see below) |
| 12 | Debug and tools | **Mostly done** (2026-12-06) | language server 2026-12-03 (section 31); unwind tables (44); `migrate` 2026-12-05; `fmt`, rename and formatting in the language server, DWARF types and variables (linux-x64), `profile` (Linux x86-64) 2026-12-05, `test` and `doc` 2026-12-08 (design note 114), register locations as location lists 2026-12-06; DWARF variables for linux-arm64, a PDB (lines, functions, variables, types) beside every windows-x64 .exe and `okayscript debug` (gdb with OkayScript printers on Linux; WinDbg or Visual Studio on Windows) 2026-12-06 (design note "Stage 12 tools") | Windows debugging not yet tried in the WinDbg or Visual Studio windows (checked by our reader, LLDB and, on CI, the console debugger cdb: a breakpoint by line, variables, the stack); arm64 DWARF not tried in a debugger on ARM64; a variable that moves between a register and memory is shown only while in its register (one range per variable); a debugger of our own; `profile` of other threads and other machines |
| 13 | ARM64 | **Done in our simulator; partly on real ARM64** | 2026-12-02/03 (sections 18, 20, 37) | the exit test asks for the whole test set on an ARM64 runner: 36 programs and 11 interop programs run there today |
| 14 | Async and networking | **In part** | async 2026-12-05: the executor, `async`/`await` and timers (and in game scripts, tasks once a frame in game time); networking 2026-12-06: `okay.net` (TCP, UDP, IPv4/IPv6 addresses, DNS of our own on Linux, `GetAddrInfoW` on Windows, `net.Poller` over epoll / `WSAPoll`), linux-x64, linux-arm64, windows-x64 in our simulator and stand-ins over loopback; async I/O 2026-12-06: `ReadAsync`/`WriteAsync`/`AcceptAsync`/`ConnectAsync` on a reactor thread over `net.Poller`, `async.ReadFile`/`WriteFile`/`AppendFile` and `async.Offload` on a blocking pool, `okay.process` (start a program without waiting, pipes, `WaitTimeout`, `Kill`, `WaitAsync`), tests run/async_net, async_files, async_process, thread_async_echo on all three targets | an IOCP / io_uring backend (Windows sockets use `WSAPoll`, files a thread pool), async socket time limits and cancelling; `okay.net` not yet run on real Windows or real ARM64; no TLS; `okay.http`, an HTTP/1.1 client and server (merged #1717, design note 124; no https) |
| 15 | Self-hosting; engine scripts native | **Started** (step 1 of 5) | lexer 2026-12-03 (section 27) | the parser, checker, lowering and back end in OkayScript; `GameScripts.dll` for engine scripts |

"Done in our simulator / stand-ins" is explained on [Platform Compatibility](Platform-Compatibility).

## What the language still lacks (design note 23.2)

The engine migration audit (2026-12-02) listed what compiled OkayScript needed before engine code could move to it,
in priority order. State on 2026-12-04:

| # | Capability | State |
|---|---|---|
| 1 | C interop (`export "C"`, `extern "C"`, `--emit obj`) | **Done** on all three targets as objects |
| 2 | Windows x64 and ARM64 targets | **Done** (Experimental on real hardware) |
| 3 | `okay.math` | **Done**; speed about 2.1x the C library in wall clock (goal 2x) |
| 4 | Wrapping and checked integer operations per operation | **Done** in the native compiler: the wrapping operators `+%`, `-%`, `*%` (round E1; they replaced `math.Wrapping*`); since 2026-12-09 `math.CheckedAdd` and the like (a `T?`), `math.SaturatingAdd` and the like, `math.AddOverflows` and the like (a `bool`, from the CPU's flags for 64-bit operands) and `math.Narrow<To>(x)` (design note 116) |
| 5 | Methods on structs, field starting values | **Done** |
| 6 | Enums with data, `match` with coverage check | **Done** |
| 7 | Generics, constraints `T: I` | **Done** |
| 8 | Heap, `Box`, destructors (then `Cleanup` methods), moves | **Done** (`string_view` borrows checked since round E5) |
| 9 | `List`, `Map`, `string`, number formatting and parsing, sort | **Done** |
| 10 | Interfaces with dynamic dispatch, `is`/`as` | **Done**, with default bodies, `extend`, a base interface, generic interfaces and generic structs implementing one (section 47) |
| 11 | Function values and closures | **Done** |
| 12 | `ref` and out parameters | **Done** |
| 13 | Typed errors | **Done**, no gaps left (sections 35, 49 to 54) |
| 14 | `okay.fs`, `okay.os` | **Done** (gaps above) |
| 15 | `class` with reference counts and `weak` | **Done** |
| 16 | Threads, atomics, locks, channels, parallel-for, thread-local storage | **Done** (spawning closures next) |
| 17 | Dynamic library loading, calls through function tables, COM-style calls | **Experimental**: `okay.dylib` (Open, Library.Symbol, Library.Close) and `TableSlot` for COM-style tables (section 60); checked here with stand-ins and the simulator, not yet on real Windows or ARM64. linux-x64 programs: **Tested and functional** since 2026-12-12 (hosted programs, design note 198); linux-arm64 programs still refused |
| 18 | Operator overloading | **Done** |
| 19 | Default argument values | **Done** |
| 20 | Compile-time choices per OS and build option | **Done**: `when` on `os`, `arch`, `release`, `debug` (section 48) |
| 21 | Tables computed at compile time | **Done**: a module variable's starting value may be a function call, run while compiling (section 57); methods, `match` and the heap inside it not yet |
| 22 | SIMD vector types | **Experimental**: ten 16-byte vector types, SSE2 on x86-64 and NEON on ARM64 (section 61; not yet run on real ARM64 or Windows) |
| 23 | Arrays over 1 MiB, growable byte buffers | **Done**: array types up to 1 GiB; module variables over 1 MiB (section 56); locals and parameters stay under 1 MiB (OS2021); `List<unsigned char>` grows |
| 24 | `dynamic` values inside module code | **Done**: okay.dynamic (null, bool, long, double, string, list, map), `as` checked while running, `d["key"]`, `d[0]`, operators, `foreach`, JSON both ways (RFC 8259) (section 62); not yet run on real ARM64 or Windows |
| 25 | Floats in registers, inlining | **Done** |

The 1 MiB limit, as the compiler says it today:

```okayscript error=OS2021
module big

function main() {
    long[200000] a
    a[0] = 1
    print(a[0])
}
```

```text
big.okay:4:10: error OS2021: an array of 200000 long is too large (the limit is 1 MiB)
        long[200000] a
             ^
```

A `List` has no such limit:

```okayscript run
List<long> a = List<long>()
for (long i = 0; i < 200000; i++) {
    a.Push(i)
}
print(a[199999])
```

```output
199999
```

## What merged most recently (2026-12-05 to 10)

Everything in this list is on main and **Implemented** unless the line says otherwise. Newest first.

| PR | What | Where to read |
|---|---|---|
| #1724 | OkayScript library: okay.math: `Expm1`, `Log1p`, hyperbolic functions, `Cbrt`, `Ldexp`, `Frexp`, `NextAfter`, `Fma`, `Erf`, `Erfc`, `Gamma`, `LogGamma`, a faster `Asin`/`Acos`; `os.SetCurrentDir`; `okay.os.cmdline`; `okay.csv`, `okay.ini`, `okay.toml`; `okay.log` with rotation; set algebra; hex and percent encoding; `import okay.math`/`text`/`random`/`time`/`json`/`log` in game scripts; design notes 170–181 | [Standard Library Reference](Standard-Library-Reference) |
| #1725 | Types: type aliases in game scripts, `AlignOf<T>()`, text constants, `math.Sqrt`/`Floor` while compiling, generic functions as values (`Twice<long>`), type arguments worked out from where the result goes | [Data Types](Data-Types-and-Variables), [Functions and Control Flow](Functions-and-Control-Flow#generic-functions), [Language Reference](Language-Reference) |
| #1723 | Game scripts: read-only parameters and `foreach` names, `Find` gives a `T?`, `switch` never falls through (engine scripts too), bit assignments, named loops | [Scripts and Programs](Scripts-and-Programs), [Functions and Control Flow](Functions-and-Control-Flow) |
| #1721 | Game scripts and programs agree on lists and maps (`[1, 2]`, `{k: v}`, `Add`, `RemoveLast`, `Contains`, `Count`, `Find`), `P { x = 1 }`, `with`, struct copies, typed list items | [Arrays and Collections](Arrays-and-Collections), [Structures and Objects](Structures-and-Objects) |
| #1717 | `okay.http`: HTTP/1.1 client and server on `okay.net`; no https | [Standard Library Reference](Standard-Library-Reference) |
| #1714 | `const` bool, char and default values, `when`, `--freestanding` | [Language Reference](Language-Reference) |
| #1686 | Faster and smaller builds: an inlining budget, unreachable functions left out, `-O` | [Compiler Commands and Options](Compiler-Commands-and-Options) |
| #1612 | `await` on sockets, files and child programs | [Multithreading and Async](Multithreading-and-Async) |
| #1604 | `okayscript debug`; PDB debug information for windows-x64 | [Compiler Commands and Options](Compiler-Commands-and-Options) |
| #1592 | The `public` step of `okayscript migrate` | [Compiler Commands and Options](Compiler-Commands-and-Options#okayscript-migrate) |
| #1575 | Speed round F1: small `if`s become conditional moves (`cmov` on x86-64, `csel` on ARM64); bounds checks taken out of counted loops (one test before the loop, the same panic if it fails); wide constants made once per loop; geometric mean about even with `g++ -O2` | [Faster Than C++](Faster-Than-Cpp), [Performance and Benchmarks](Performance-and-Benchmarks) |
| #1584 | `okay.net`: TCP, UDP, IPv4/IPv6 addresses, name lookup (our own DNS on Linux), `net.Poller`; programs only; real Windows unverified | [Standard Library Reference](Standard-Library-Reference#okaynet) |
| #1582 | Game scripts: `async` tasks run once a frame in game time; the hopper example scene | [Multithreading and Async](Multithreading-and-Async#tasks-in-engine-scripts) |
| #1576 | One lexer for the engine, the VM and the native compiler (step 1 of one front end; nothing reads differently) | [Compiler Architecture](Compiler-Architecture#2-the-lexer), [Scripts and Programs](Scripts-and-Programs#one-language-later) |
| #1577 | `async`/`await` and events, in programs and in scripts | [Multithreading and Async](Multithreading-and-Async#async-and-await), [Structures and Objects](Structures-and-Objects) |
| #1581 | Windows releases ship the native compiler: `Tools\okayscript.exe build` works there | [Getting Started](Getting-Started), [Compiler Commands and Options](Compiler-Commands-and-Options) |
| #1578 | Round E8: `export "C"` lists, safe forms instead of pointers, `defer` | [Native Library Interoperability](Native-Library-Interoperability), [Memory Management](Memory-Management) |
| #1579 | Speed round I1: devirtualization, smarter inlining, calls run while compiling, escape analysis | [Performance and Benchmarks](Performance-and-Benchmarks#interprocedural-optimizations-round-i1) |
| #1573 | `okayscript migrate`: upgrade a project's scripts to the current syntax | [Compiler Commands and Options](Compiler-Commands-and-Options#okayscript-migrate) |
| #1565, #1562, #1561, #1560 | Rounds E1 to E7, `function` syntax, `okay.*` names, programs without `main` | [Expressiveness rounds](#expressiveness-rounds) |

## Coming next (not merged)

**Not merged.** These are on branches and are **not** in the compiler on main: nothing here can be used yet, and no
page shows them as working code. Each moves into the tables above when it merges.

| Branch | What it adds |
|---|---|
| `claude/okayscript-unify-15` (in review) | **Planned.** Built on `claude/okayscript-unify-14` (#1788). In `okayscript script`: a List, Map or dynamic walked by a `foreach` cannot change or move inside it (OS2006, OS2057), a dynamic in an item or a field stays with its owner (OS2058), `"a" < d` refused (OS2012), `"x" + d` a dynamic, `List<dynamic>` items made dynamic, two-word type arguments (`MaxValue<unsigned char>()`), a generic call whose T only literals decide takes the type its value goes to, typed lambdas and lambdas held in a local checked against an event, `t.Append(t)` refused (OS2049), and text appends in place (`run/dynamic_json_big` 35 s to 0.3 s) (design note 241); module files run (OS2111, OS2014), `main` beside top-level statements refused (OS2110), `import okay.collections`, Compare on numbers, `main() -> int` as the exit code, and four silent differences fixed: `switch` on longs, broken UTF-8 counts, `own T` generics, a `catch` that hid a compile-time check; 131 of the 475 native `run/` programs now give their output unchanged under `okayscript script` (design note 242) |
| `claude/okayscript-stdlib` (in review) | **Planned.** Reading mail: `okay.pop3` (RFC 1939, CAPA, AUTH PLAIN or USER/PASS) and `okay.imap` (RFC 9051 and RFC 3501 servers: a tokenizer, literals both ways, LOGIN, AUTHENTICATE PLAIN, SELECT, LIST, SEARCH, FETCH, STORE, COPY, EXPUNGE; modified UTF-7 names), each with a TLS module (`okay.pop3s`, `okay.imaps`: STLS/STARTTLS and implicit TLS); shared `net.LineBuffer`, `okay.sasl`, `text.ParseDigits` |
| `claude/okayscript-codegen-float` (in review) | **Planned.** A speed fix in OkayCodegen's x86-64 back end: float conversions and square roots no longer wait on their register's old value (XORPS first), `float_bench` added to the benchmark set; 1.76x to 1.22x of `g++ -O2` on it, the same output bits ([Performance and Benchmarks](Performance-and-Benchmarks#other-measurements)) |
| `claude/okayscript-stdlib` (GIF and JPEG) | **Planned.** Reading GIF and JPEG pictures in [okay.image](Standard-Library-Reference#okayimage): `ReadGif`, `ReadGifFrames` (every frame with its delay and disposal; GIF89a) and `ReadJpeg`, `ReadJpegInfo` (baseline, extended and progressive JPEG, grey or YCbCr, any sampling factors, restart intervals, the Exif orientation reported; ITU-T T.81, JFIF 1.02), and `Read` telling them apart. Not in it: writing them, CMYK, arithmetic and lossless JPEG |
| `claude/okayscript-unify-13` (in review) | **Planned.** Merged already: read-only slices `const T[]` and a standard library threads can use (#1759); `panic(text)`, throwing tests, several `catch` clauses, okay.http on raw bytes, typed-error checks in scripts, `finally`, `const T[]` fields and results, fixed arrays as values in scripts (#1764); `extend`, generic structs' methods, `Self`, generic interfaces and List methods in scripts (#1765). In review (`claude/okayscript-unify-5`): a text literal as a `Map<string, V>` key, `m[k] = v` adding a key, one `Map.Get`, text byte methods in scripts (design note 215). On this branch: `s[i]` a byte in scripts, `s.Hash()`, `m[k] += v` of a missing key (design note 216); tuples in scripts (design notes 217, 218); okay.os's process functions in scripts (design note 219); the native format marks in a script's holes (design note 220); okay.text's string appends in scripts (design note 221); okay.text's parsing, prefix readers, UTF-8 functions and `foreach` over text in scripts (design note 222); slices of text `s[a..b]` in scripts (design note 223); on the next local branch (unify-9, not pushed): Equality, Hashing, Ordered, Copying and Text made from a struct's fields in scripts (design note 224); on unify-10: `print` of a literal past int, a slice of a `string` and the Hash of an enum case with data as natively (design note 225); the native sort's order of equal items, StableSort and SortBy in scripts (design note 226); on unify-11: a slice of a `string` field or parameter and an enum case value without a name refused as natively (design note 227); `import okay.base64` in scripts (design note 228); on unify-12: okay.random's last functions, arrays lent to Shuffle and arrays of two-word number types in scripts (design note 229); okay.math's checked and saturating operations in scripts (design note 230); on the next local branch (unify-13, not pushed): queries (Keep, Convert, Total, `foreach (i, x in xs.Indexed())`, `(a..b)`, `Iterate` and the rest) in scripts with the native results and refusals (design note 231); events with parameters, their methods and `own` handlers in scripts (design note 232); okay.async's Delay and Offload, `await .. catch` in scripts (design note 233); `Case(from E e)` (also `try F()` passing an error on as it) and one typed `catch` clause as natively in scripts (design note 234); on the next local branch (okayscript-vm-math, not pushed): okay.math's own compiled code for the transcendental functions in scripts, the same bits as a program (design note 235); on the next local branch (unify-14, not pushed): `dynamic`, `ParseJson` and `JsonError` in scripts with the native rules and messages, a dynamic map's key order (design note 236); events' handlers checked (OS2002, OS2064, OS2224) and OS2112 for a top-level variable used in a function, as natively (design note 237); `await` only inside an async function (OS2202) in scripts, the top level waits with `t.Wait()` (design note 238); okay.sync's Atomic, Order and Fence in scripts and `t.Wait()` inside a task (design note 239); okay.math's overflow tests, MinValue, MaxValue and Narrow in scripts, and the work order's step 10 checked again (design note 240) |
| `claude/okayscript-systems` (in progress) | **Planned.** Design note 198: hosted linux-arm64 programs; the Windows TLS client and server through SChannel (TLS 1.3 through SCH_CREDENTIALS) are written on `local/okayscript-web-3`/`-web-4` (built and PE-checked; a real Windows run is in okaycodegen-run, not run yet). Done on that branch and tested on linux-x64: hosted linux-x64 programs (okay.dylib in programs), okay.crypto, streamed bodies in okay.http, okay.tls (client and server over libssl), okay.https and Unix domain sockets in okay.net |
| `claude/okayscript-unify-12` (in review) | **Planned.** Merged already: read-only slices `const T[]` and a standard library threads can use (#1759); `panic(text)`, throwing tests, several `catch` clauses, okay.http on raw bytes, typed-error checks in scripts, `finally`, `const T[]` fields and results, fixed arrays as values in scripts (#1764); `extend`, generic structs' methods, `Self`, generic interfaces and List methods in scripts (#1765). In review (`claude/okayscript-unify-5`): a text literal as a `Map<string, V>` key, `m[k] = v` adding a key, one `Map.Get`, text byte methods in scripts (design note 215). On this branch: `s[i]` a byte in scripts, `s.Hash()`, `m[k] += v` of a missing key (design note 216); tuples in scripts (design notes 217, 218); okay.os's process functions in scripts (design note 219); the native format marks in a script's holes (design note 220); okay.text's string appends in scripts (design note 221); okay.text's parsing, prefix readers, UTF-8 functions and `foreach` over text in scripts (design note 222); slices of text `s[a..b]` in scripts (design note 223); on the next local branch (unify-9, not pushed): Equality, Hashing, Ordered, Copying and Text made from a struct's fields in scripts (design note 224); on unify-10: `print` of a literal past int, a slice of a `string` and the Hash of an enum case with data as natively (design note 225); the native sort's order of equal items, StableSort and SortBy in scripts (design note 226); on unify-11: a slice of a `string` field or parameter and an enum case value without a name refused as natively (design note 227); `import okay.base64` in scripts (design note 228); on unify-12: okay.random's last functions, arrays lent to Shuffle and arrays of two-word number types in scripts (design note 229); okay.math's checked and saturating operations in scripts (design note 230) |
| `claude/okayscript-openwar-needs` (in progress) | **Planned.** Library modules a map-based multiplayer game server needs (`docs/design/okayscript_openwar_needs.md`): `okay.protobuf` (wire format), `okay.tiles` (Web Mercator, tiles, quadkeys), `okay.geometry` (simplification, clipping, point-in-polygon, area, ring assembly), `okay.mvt` (Vector Tile 2.1), `okay.spatial` (R-tree, geohash), `okay.osm` (PBF reader), a pull reader in `okay.xml`, topics in `okay.sync`, signals in `okay.os`, `okay.jobs` (cron, retries), fields in `okay.log`, `okay.metrics`, `okay.cache`, `okay.bigint`, `okay.decimal`, `okay.jwt`, `okay.supabase` |
| `claude/okayscript-db-tls` (in progress) | **Planned.** okay.db.postgres on top of okay.crypto and okay.tls: SCRAM-SHA-256 sign-in (RFC 7677), TLS after PostgreSQL's SSLRequest (`sslmode`, `sslrootcert`; the certificate always verified), peer sign-in over Unix sockets (a host that is a folder); MD5 refused. The databases themselves (`okay.db`, SQLite, PostgreSQL, Redis) merged as #1752: [Databases](Databases) |
| `claude/okayscript-lang-11` (in progress) | **Planned.** Types and compile time, design notes 153 to 157: in the script VM generics (functions, structs, classes, methods, constraints), enums whose cases carry values with `match`, `E.Count`/`Cases()`/`FromValue`/`T[E]`, `const assert`, constants refused as natively, interfaces, `when`; natively constant arrays inside functions, a generic function value from the function type it goes to, `os`/`arch` as values, `-D NAME=VALUE` build flags; a method's field read is never a caller's local in `okayscript script`; a thrown error may not hold a view of a string that ends first (OS2157, design note 194); `okayscript script -D NAME=VALUE` (design note 195); locals and fields of a function type and a function as a value in `okayscript script` (design note 196); `x[i]` through `Get` and the OS2065 operator shape checks in `okayscript script` (design note 197) |
| `claude/okayscript-library-more` (in progress) | **Planned.** In `okayscript script`: the library's throwing and `ref` functions with `F(..) catch v`, `try F(..)` and `catch (E e)`, okay.csv, okay.ini, okay.toml (read and write), and on the command line okay.fs, okay.os, okay.os.cmdline and a Logger's `ToFile` (design note 182); `math.LogGamma` within 1.4 ulp below 0 too and `Erfc`'s subnormal answers rounded once (183); `text.AlignLeft`/`AlignRight`/`AlignCenter`, `GroupDigits`, `List.PartialSort`/`PartialSortBy`/`Reverse`, `DateTime.Format`, and `Deque`, `PriorityQueue`, binary search in scripts (184); `toml.Write` and okay.xml, an XML 1.0 reader without a DTD (185). Not in it: `json.Read<T>` and `SortedMap` in scripts, an XML writer |
| `claude/okayscript-lang-10` (in progress) | **Planned.** The first steps of one type checker for game scripts and programs: `okayscript script` knows the type of a call, a field, a list item and a `var`'s value before the script runs and refuses what the native compiler refuses (design note 190); `print(a, b)`, `for x in xs`, the operator methods `Plus` .. `Compare` and `return n` as the exit code on both sides (191); a bare `{ .. }` block, `List<T?>`, and `defer`'s move and pattern-name checks in the script VM (192); `as string`/`as bool` from numbers, `int(x)`, enum cases in arithmetic and function-type parameters as natively (193) |
| wasm32 in the browser (#1753, merged 2026-12-12) | **Experimental** (headless Chromium). `okayscript build --target wasm32`: a WebAssembly module and its JavaScript loader for browsers (OkayCodegen's wasm32 back end and our own validator), the standard library's system calls answered by the loader, `export "C"` and `extern "C"` as JavaScript interop (OS2264), `when os == web` / `arch == wasm32`; SIMD vectors (wasm SIMD128); `okay.web` (the page: elements, events, timers, frame calls, storage; OS2265); then threads (`docs/design/okayscript_wasm.md`) |
| wasm32 on servers (`claude/okayscript-wasm`, second PR) | **Experimental** (tested in headless Chromium, not yet run on Deno). The wasm32 module as a Supabase Edge Function or under any Deno.serve (for OpenWar): calls that wait suspend main on a Promise (JSPI), TCP sockets and name lookup through a provider shaped like Deno's API (Deno itself under Deno), exported functions that wait (`prog.waiting`), a server program (`net.Listen` and `http.Serve`) answering requests through `serveOkayScript`, `okay.crypto` (hashes, HMAC, PBKDF2, random) through Web Crypto and `okay.tls` clients through the host's TLS (`docs/design/okayscript_wasm.md` section 7a). Not yet: Argon2id and the other libsodium-only functions, UDP, `net.Poller`, a run on Deno. `--no-threads` and `--no-jspi` for hosts without shared memory or JSPI (Supabase's Edge Runtime; #1776, merged; OpenWar's server runs this way on Supabase), a stack trace on a panic (#1783, merged). Being added (Planned until merged): slices of numbers and structs across the JavaScript boundary (typed arrays and objects), okay.http and okay.https in a page through its fetch |
| `claude/okayscript-web-9` (in review) | **Experimental** (headless Chromium only). W10's browser APIs: a WebSocket client (`okay.web.websocket`: the same `websocket.Message` and `WsError` as the native client, messages to handlers), IndexedDB as a key/value store (`okay.web.indexeddb`) and canvas 2D drawing (`okay.web.canvas`: rectangles, paths, text, images, pixels); W13's tooling: `okayscript build --target wasm32 --site <folder>` (app.wasm, app.js, an index page), `--package` (content-hashed copies, gzip copies from okay.compress), `--source-map` (Source Map revision 3 from the back end's line table), `--deps`, and `okayscript serve --app` (the front end built again when a file it uses changes; `dev.Frontend`); checked by `tests/wasm/socket`, `storage`, `canvas`, `hotreload`, `sourcemap` and `notes/run_packaged.js` (the Notes app packaged, served by the dev server and by a plain static server). WebGL and WebGPU not started |
| merged #1785 (`claude/okayscript-web-8`) | **Experimental** (headless Chromium only). W12's last parts: keyed lists (`Page.KeyedList`, `hydrate.Keyed`, `hydrate.Build`, `hydrate.ListChanges`; `Patch` also sets the bindings of a component's root), `okay.web.fetch.Send` (okay.http's client in the browser), `Element.InsertBefore`, `AppendText`, `web.NoElement`, and the Notes front end in OkayScript (`client.okay`: hydration, routing, keyed lists, fetch), checked by `tests/wasm/keyed` and `tests/wasm/notes` |
| `claude/okayscript-web-8` (in review) | **Experimental** (headless Chromium only). W12's last parts: keyed lists (`Page.KeyedList`, `hydrate.Keyed`, `hydrate.Build`, `hydrate.ListChanges`; `Patch` also sets the bindings of a component's root), `okay.web.fetch.Send` (okay.http's client in the browser), `Element.InsertBefore`, `AppendText`, `web.NoElement`, and the Notes front end in OkayScript (`client.okay`: hydration, routing, keyed lists, fetch), checked by `tests/wasm/keyed` and `tests/wasm/notes` |
| `claude2/okayscript-stdlib-gaps` | buffered `okay.io`, seek and reads at an offset, environment changes, a working folder for a started program; `Once`, `WaitGroup`, `Condition`, `RwLock`, timed waits, `thread.Pool` (no PR) |
| `claude2/okayscript-vectorize-2` | a loop vectorizer and `--cpu` levels (no PR) |
| `claude2/okayscript-pgo-lto` | profile-guided builds, whole-program removal of unused code, code alignment (no PR) |

## Tools

The plan for the `okayscript` command (design note 10):

| Tool | State |
|---|---|
| `okayscript build`, `check`, `run` | **Done** |
| `okayscript script` (the script VM; the command picks the way, 2026-12-05) | **Done** |
| `okayscript lsp` | **Done** (rename and formatting since 2026-12-05; several diagnostics per file with warnings, find references, highlights, signature help, workspace symbols, incremental sync and the "did you mean" quick fix since 2026-12-09; semantic tokens, inlay hints for `var` types, folding ranges and "N references" code lenses since 2026-12-12, and the VS Code extension 0.3.0 sends edits as ranges). Experimental: never tried in a real editor session |
| Compiler reports | **Done** 2026-12-09: every independent mistake of a run (up to 20), warnings `OS3001` to `OS3006` with `--warnings-as-errors` and `--no-warnings`, "did you mean" for unknown names. 2026-12-12: several syntax mistakes in one function body (the parser goes on at the next statement, with a fixed corpus of cases that must not cascade), "did you mean" for misspelt keywords, warnings `OS3007` (a name that hides a function or a type) and `OS3008` (a dropped result of a call that changes nothing), `--report json`. Not done: `--explain CODE`; a compiled standard library kept between runs (D-20: a hello-world `check` takes 0.09 s, one importing five large modules 0.27 s, so it is not worth its risk yet) |
| VS Code extension | **Written**, unverified in VS Code |
| `okayscript test` | **Done** 2026-12-08: `okayscript test [files or folders] [--filter text] [--release]` runs the `@test` functions of module files that import okay.test (`test.Equal`, `test.True`, `test.Near`), each test in its own process (a panic fails only that test); Linux x86-64 tested, Windows unverified |
| `okayscript fmt` (one fixed style) | **Done** 2026-12-05: `okayscript fmt [--check] <files or folders>`, and Format Document in the language server |
| `okayscript doc` (internal pages from `///` comments) | **Done** 2026-12-08: `okayscript doc <files or folders> [-o folder]`, one Markdown page per module: public types, fields, methods, cases, constants and functions with their declarations and `///` comments |
| `okayscript migrate` (old script files to module files) | **Done** 2026-12-05 (point 14 above) |
| `okayscript debug` (breakpoints, stepping, locals on our DWARF) | **Done** 2026-12-06: builds with `--no-opt` and starts gdb with printers for `string`, `List` and `Map` (Linux), or WinDbg / Visual Studio with the program's PDB (Windows, not yet tried there); `--no-launch` and `--mi` for editors |
| `okayscript profile` | **Done (simple)** 2026-12-05: a sampling profiler on Linux x86-64 (ptrace, the main thread, 1 ms), the busiest functions and lines |
| Projects: `okayscript.toml`, `okayscript new` (templates cli, library, server, game-server, website, embedded), `build`/`run`/`check`/`test`/`doc` on a project | **Done** 2026-12-12 ([Projects and Packages](Projects-and-Packages)); Linux x86-64 tested, Windows unverified; templates webapp, desktop, mobile, game and system wait on their libraries |
| `okayscript bench` and okay.bench | **Done** 2026-12-12: `@bench` functions, each timed in its own process as a release build, the median per call |
| Packages: `okayscript add`, `fetch`, `pack`, `publish`, `okayscript.lock` | **Experimental** 2026-12-12: path, archive (POSIX ustar) and folder-registry dependencies, semantic-version requirements, a lock with size and SHA-256 (libsodium, loaded while the command runs). **Planned**: signatures with libsodium, a hosted registry on our own server (owner's go-ahead) |
| `okayscript repl` | **Experimental** 2026-12-12: on the script VM; values printed, definitions kept, `:reset`, `:quit` |
| The engine's Script Editor with checker errors for module files | **Experimental** 2026-12-08 (`claude/script-editor-both`, not merged yet): programs and module files get the compiler's errors, completion and hover from `okayscript lsp`; game scripts keep the VM's; not yet tried in the real editor window |

## Every kind of development (2026-12-12)

The owner asked for OkayScript to become a general-purpose language for every kind of software. The audit and the one
capability tracker are the internal record `docs/design/okayscript_capabilities.md`: one row per capability of the
owner's request (250 rows), each with one of the statuses Not implemented, Partially implemented, Implemented but
untested, Tested and functional or Production-ready, and the test that proves it. On 2026-12-12: 58 rows Tested and
functional (command-line tools, automation, concurrency, files, networking, HTTP/1.1, the data formats, the test
runner, the formatter, the debugger, C interop on linux-x64, desktop controls and the reference text editor on Linux
X11, on a branch not merged yet), none Production-ready, 118 Not implemented (most of web, mobile, databases, AI and
science).

Foundations, each unlocking several kinds of software. All are **Planned** (none is on main):

| Foundation | Unlocks | State |
|---|---|---|
| Packages and projects: a project file, dependencies with versions, `okayscript new <template>`, build/run/test/publish | every kind | **Planned**: in progress on `claude/okayscript-workflow` (not merged) |
| Calling C from programs, `okay.dylib` on Linux, Unix domain sockets, TLS, cryptography over libsodium, HTTP streaming | desktop on Linux, systems, databases, servers | **Planned**: in progress on `local/okayscript-systems` (not merged) |
| WebAssembly, JavaScript interop, browser and DOM bindings, WebSocket | web | **Planned**: in progress on `local/okayscript-web` (not merged) |
| One language for game scripts and programs | games, mobile games | **Planned**: in progress (not merged) |
| Database clients (SQLite file format, PostgreSQL, MySQL, SQL Server, Redis) | databases, backends | **Implemented** for SQLite, PostgreSQL and Redis (#1752, [Databases](Databases)); PostgreSQL TLS and SCRAM in progress on `claude/okayscript-db-tls`; MySQL and SQL Server **Planned** |
| `okay.window`: windows, events, pixels, text, clipboard for programs without the engine; controls (text areas, lists, scroll areas, menus, a status line, a file dialog), a Windows back end over user32 and gdi32, and the reference text editor | desktop applications | **Planned**: in progress on `local/okayscript-domains` and `local/okayscript-desktop` (not merged) |
| New targets: android-arm64, windows-arm64 | mobile, Windows on ARM | **Planned**, not started |
| Freestanding runtime: a heap over a given block, `volatile`, sections, inline assembly | embedded, kernels | **Planned**: `--freestanding` is Experimental; the rest not started |

## Planned and not started

None of these compile today; the design note gives the intended shape (as `text` sketches only):

- An IOCP backend on Windows and io_uring on Linux (stage 14). `async`/`await`, the executor, timers, `okay.net` (TCP,
  UDP, DNS, the poller; see [Standard Library Reference](Standard-Library-Reference#okaynet)) and awaiting sockets,
  files and programs (2026-12-06, design note 73.7) are done.
- `okay.io` buffered readers and writers; `okay.crypto` will call libsodium through C interop when needed (CLAUDE.md rule
  18: cryptography is never written by us).
- Engine module scripts compiled into `GameScripts.dll`, loaded only when its SHA-256 matches the game's manifest
  (stage 15, design note 7).

## Decisions already taken

From design note 23.4 and the stage reports; the owner can change any of them:

- **No function overloading**; default argument values instead.
- **Operators** are methods with fixed names (`Plus`, `Equals`, `Compare`...).
- **Errors are enums** returned in a register, or in a slot the caller gives when they are larger than 8 bytes or own
  something (no exception tables, no unwinding, no `Error` interface).
- **No JIT.** The script VM stays for engine scripts; typed code is compiled ahead of time.
- **One IR**, OkayCodegen's, shared with okay-cc; it stays non-SSA and the passes use dataflow facts (opt/opt.hpp).
- **No cycle collector** for classes; `weak` breaks cycles.
- **Threads are checked at compile time** for races; `unsafe` code is trusted.
- **C++ interop only through C functions** (no C++ name mangling or classes across the boundary).
- **macOS and Windows on ARM are parked** with the rest of the non-Windows desktop work (CLAUDE.md rule 14).

## Rules that decide what is built next

- **Speed first (CLAUDE.md rule 2b).** While a benchmark is outside 2x of `g++ -O2` or the geometric mean outside 1.3x, no
  new language features are added. The target was met on 2026-12-03 and is kept by the benchmark check; `okay.math`
  (about 2.1x, goal 2x) is worked on alongside. See [Performance and Benchmarks](Performance-and-Benchmarks).
- **Security first.** No open security finding may remain in a system that gets new features.
- **Our own code (CLAUDE.md rule 19a).** Every part is written from specifications, manuals and papers; nothing is taken
  from GCC, LLVM, Rust, Go or any other compiler. Each stage report lists what it was written from.
- **Improve in place (rule 19d).** No second copy of a system; the self-hosted parts replace the C++ parts only after
  they give the same results.

## How this page is kept true

Every change to the language, the compiler or the standard library updates this page and the other pages under
`docs/wiki/okayscript/` in the same change, and keeps `python3 scripts/wiki_examples.py` passing (see the [AI
Developer Guide](AI-Developer-Guide#keeping-the-wiki-true)). When a stage report is added to the design note, its row
here changes too.

## Sources

- `docs/scripting/okayscript_systems_design.md`: section 11 (stages and exit tests), 23.2 (what the language lacks),
  23.4 (decisions), 10 (tools), and the stage reports 13 to 54.
- `STATUS.md` (the row "OkayScript as a systems language" and the "Last updated" line of 2026-12-04, after #1552).
- The compiler's refusals of later-stage words: `okayscript/native/src/ModuleParser.cpp` (`LaterStage`), `Check.cpp`
  (OS2011 messages).
- Real-hardware runs: `.github/workflows/okaycodegen-run.yml`.
