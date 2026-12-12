# Scripts and Programs

OkayScript runs in two ways. A **compiled program** is turned into a real executable by the native compiler
(`okayscript run`, `build`, `check`). A **game script** runs on the script virtual machine (VM), the way the engine
runs the Script component on an object (`okayscript script` on the command line). The two share a lot of syntax, but
not all of it, and the same text can mean different things. This page says plainly which feature works where, what
differs, and how to pick.

Status: both ways are **Implemented**. Making them one language (one parser, one checker, typed numbers in scripts) is
**Incomplete**: step 1 of 5, one lexer, is done (see [One language later](#one-language-later)).

**Contents**

- [The two ways at a glance](#the-two-ways-at-a-glance)
- [Which one to use](#which-one-to-use)
- [The same text, the same numbers](#the-same-text-the-same-numbers)
- [What works where](#what-works-where)
- [Library modules in scripts](#library-modules-in-scripts)
- [Side by side: the same job both ways](#side-by-side-the-same-job-both-ways)
- [Game scripts in the engine](#game-scripts-in-the-engine)
- [Both kinds in the Script Editor](#both-kinds-in-the-script-editor)
- [Engine systems written in OkayScript](#engine-systems-written-in-okayscript)
- [Moving old scripts forward: okayscript migrate](#moving-old-scripts-forward-okayscript-migrate)
- [One language later](#one-language-later)
- [Sources](#sources)

## The two ways at a glance

| | Compiled program | Game script |
|---|---|---|
| Command | `okayscript run f.okay`, `okayscript build f.okay -o f`, `okayscript check f.okay` | `okayscript script f.okay` (or the bare `okayscript f.okay`) |
| In the engine | engine systems built into the engine ([below](#engine-systems-written-in-okayscript)) | the Script component on an object, in the editor's Play mode and in exported games |
| Types | checked while compiling: every variable has one type | checked while running; `var` takes any value |
| Numbers | `int` is 32-bit, `long` 64-bit, `double` 64-bit float, and so on; exact integer maths | `okayscript script`: the same types and rules (since 2026-12-08); in the engine a number is a 32-bit float and a typed `int` drops decimals when it is set |
| Mistakes | found before the program runs (error codes `OS....`) | found when the line runs (an error with its line and column) |
| Speed | machine code, about as fast as C++ `-O2` ([Faster Than C++](Faster-Than-Cpp)) | bytecode on a stack machine: much slower, fine for game logic |
| Memory | owners and destructors, no garbage collector ([Memory Management](Memory-Management)) | reference counting; a cycle is never freed |
| Files, processes, network | `okay.fs`, `okay.os`, `okay.net` | command line only: a small system library; game scripts get none |
| Safety limits | checks at run time; a failed check is a panic (exit code 70) | a budget of instructions, memory and call depth (`--max-instructions`, `--max-memory`, `--max-depth`) |

The command decides, not the file. A file without a `module` line can be given to either. A file with a `module` line
is always a compiled module: the VM refuses it at that line.

## Which one to use

- **A game object's behaviour** (move, react to a hit, wait two seconds, raise an event): a game script. It can be
  changed while the game runs (hot reload), it reaches the engine through `Okay.*`, and a mistake in it never crashes
  the game.
- **A tool, a command-line program, a server, number crunching**: a compiled program. It is fast, its types are checked
  before it runs, and it can read files, start processes and use the network.
- **A library that C or C++ code calls**: a compiled module built with `--emit obj`
  ([Native Library Interoperability](Native-Library-Interoperability)).
- **Not sure?** Write the logic as a compiled program first if it is heavy or must be exact (money, big counts, bit
  work). A game script's numbers in the engine are 32-bit floats, so a count over about 16 million stops being exact
  there (`okayscript script` has the compiled program's exact numbers).

## The same text, the same numbers

Since 2026-12-08 the command-line script runner (`okayscript script`) uses the compiled program's numbers: whole numbers
with their exact types (`int` 32-bit, `long` 64-bit, `unsigned char` 8-bit and so on), 64-bit `double` and 32-bit
`float`, the same division, overflow and divide-by-zero rules, and the same printing. The same three lines print the
same number both ways:

```okayscript run
int a = 7
int b = 2
print(a / b)
```

```output
3
```

```okayscript vm
var a = 7
var b = 2
print(a / b)
```

```output
3
```

`var a = 7` is an `int`, as in a compiled program, so `7 / 2` drops the rest. The game scripts inside the engine keep
their old numbers for now (every number a 32-bit float, so there `7 / 2` is `3.5`): the engine's scenes store floats,
and changing that is the owner's decision. Where the two ways still differ:

| Text | Compiled program | `okayscript script` | Game script in the engine |
|---|---|---|---|
| `7 / 2` with whole numbers | `3` | `3` | `3.5` |
| `x / 0` with whole numbers | a panic: `division by zero`, exit code 70 | the same panic, exit code 70 | `0`, no error |
| an `int` past 2,147,483,647 | a panic (`integer overflow in int addition`); with `--release` it wraps | the same panic | keeps counting (a float) |
| `1.0 / 0.0` | `inf` | `inf` | `0` |
| `print(0.1 + 0.2)` | `0.30000000000000004` | `0.30000000000000004` | `0.3` |
| mixing types (`int` with `unsigned int`, an `int` variable with a `double`) | refused while compiling (OS2012) | not checked yet: the wider type or a double | floats |
| a top-level variable | a local variable of the program; functions cannot see it (OS2112) | the same since 2026-12-12 (OS2112 while reading, design note 237); a file `import "file.okay"` loads keeps its variables for its functions | a global; every function sees it |
| a `module name` file | its variables are module variables its functions see; declarations only (OS2111); a program's runs its `main` (OS2014 without one) | the same since design note 242 | refused at the `module` line |
| `function main()` beside top-level statements | refused (OS2110) | the same since design note 242 | `main` runs after the top level |
| a name nobody declared | refused while compiling (OS2001) | an error with its line and column | reads as `0` (null) |
| `a[99]` outside a list | a panic: index out of range | reads as `0` | reads as `0` |
| `"HP " + 3` | refused: `+` does not join text; write `$"HP {3}"` | `"HP 3"` | `"HP 3"` |

Always write the command: `okayscript run prog.okay` for a program, `okayscript script game.okay` for a script.

## What works where

"Both" means both ways have it, with the same meaning unless the note says otherwise. Each row links to the page that
explains it.

| Feature | Compiled program | Game script | Notes |
|---|---|---|---|
| `print`, comments, optional semicolons | yes | yes | in the engine a script writes with `Okay.log(...)` |
| Top-level statements, no `main` needed | yes | yes | [Language Reference](Language-Reference#program-files) |
| `function Name(params) -> type` | yes | yes | a script may leave parameters untyped: `function F(a)` |
| Default parameter values | yes | yes | [Functions and Control Flow](Functions-and-Control-Flow) |
| Named arguments `F(1, b: 5)` | yes | yes | |
| `if`, `while`, `for`, `do`-`while`, `switch`, `break`, `continue` | yes | yes | |
| `foreach` | yes | yes | |
| `for x in xs` (the items of a collection) | yes since 2026-12-10 (design note 191; before, OS1002) | yes | the same loop as `foreach (x in xs)`: the name is read only |
| `for i in a..b`, `foreach (i in a..b)` | yes | yes (since 2026-12-10; before, refused) | the same rules: `b` worked out once and first, `i` read only, the ends' type (a script finds a wrong type or a float end while running) |
| `repeat N { }`, `repeat { } until (c)` | yes | yes (since 2026-12-10; before, refused) | [Functions and Control Flow](Functions-and-Control-Flow#repeat) |
| `~x` (bitwise not) | yes | yes | [Language Reference](Language-Reference#operators-and-precedence) |
| Constant arrays `const int[] K = [..]` | yes, also inside functions (2026-12-10) | `okayscript script`: yes since 2026-12-10 (design note 155): changes refused, `var t = K` a copy | [Data Types and Variables](Data-Types-and-Variables#constant-arrays) |
| `const assert(condition, "message")` | yes, while compiling | `okayscript script`: yes since 2026-12-10, before the program's statements run (design note 155) | [Data Types and Variables](Data-Types-and-Variables#checks-while-compiling-const-assert) |
| `a ? b : c` | no (use `if` as a value) | yes | [Functions and Control Flow](Functions-and-Control-Flow#if-and-match-as-values) |
| `T?`, `None`, `??`, `?.`, `is Has(v)` | yes | `okayscript script`: yes since 2026-12-10 (design note 138), and a `T?` variable used as its item is refused before the script runs (design note 146); in the engine `None` is `null` | [Data Types and Variables](Data-Types-and-Variables#shorter-optionals) |
| `match` (statement and value) | yes | yes since 2026-12-10, the same patterns and checks (OS2050, OS2051) | [Functions and Control Flow](Functions-and-Control-Flow#match) |
| Plain enums (`enum Color { Red, Green }`) | yes; a case prints its name | yes; `okayscript script` prints the name since 2026-12-10 (design note 142), and refuses a case in arithmetic, ordered or compared with a number before the script runs (design note 193); the engine prints the number | [Structures and Objects](Structures-and-Objects#enums) |
| Operators on structs: methods `Plus`, `Minus`, `Times`, `Divide`, `Remainder`, `Negate`, `Equals`, `Compare` | yes | yes since 2026-12-10 (design note 191; before, `a + b` gave a wrong answer without a word), also `function Plus(this, V o)`; the older `static V operator +(V a, V b)` still works in scripts | [Structures and Objects](Structures-and-Objects); `+` on a struct with no `Plus` is OS2012 on both sides, a method of the wrong shape (an `Equals` that returns no bool, a `Compare` that returns no signed whole number) OS2065 on both sides since design note 197 |
| `x[i]` on a struct: methods `Get` (read) and `At` (change) | yes | reading through `function Get(this, I index) -> ref T` since 2026-12-10 (design note 197); `x[i] = v` through `At` is refused with its line (the VM has no `ref` results yet), and a `ref` result on any other function too | `[ ]` on a struct whose Get has no `ref` result is OS2065 on both sides |
| `print(a, b, c)` | yes since 2026-12-10 (design note 191; before, OS2005): the values with a space between them | yes | |
| `return n` at the top level: the exit code | yes | `okayscript script`: yes since 2026-12-10 (design note 191; before, the script ended with 0); `exit(n)` too | |
| Wrapping operators `+% -% *%` (and `+%=` ..) | yes | `okayscript script`: yes since 2026-12-10, the same results; in the engine plain `+ - *` | [Data Types and Variables](Data-Types-and-Variables) |
| Enums with data | yes | `okayscript script`: yes since 2026-12-10 (design note 154): made, matched, compared and printed as natively | [Structures and Objects](Structures-and-Objects#enums-with-data) |
| Escapes `\n \t \r \0 \\ \" \'`, `\u{263A}` and `\xHH` (one byte) in text | yes | yes (since 2026-12-08; before, `\r`, `\0`, `\'` and `\u{..}` lost their backslash) | any other escape (`\q`) and a `\x` without two hex digits are an error on both sides (OS1001); one reader of escapes for both |
| Number literals: `42`, `2.5`, `.5`, `1e3`, `1.5e-7`, `0xFF`, `0b1010` | yes | yes (since 2026-12-08; before, a script refused exponents, hex and binary) | the same lexer reads them for both, and refuses `1.2.3`, `12abc`, `1_000`, `0x12G4` and `1e999` the same way; a script's number model still differs (below) |
| Character literals `'a'`, `'é'`, `'\u{1F600}'` | yes, a `char` (a code point) | yes, read the same (exactly one character, the same errors); `okayscript script`: a `char` (a code point) since 2026-12-08; in the engine, text of that one character | `'ab'`, `''`, `'\q'` and `'\u{D800}'` are errors on both sides |
| Number types `signed char` ... `unsigned long`, `float`, `double`; overflow and divide-by-zero panics | yes | `okayscript script`: yes, the same rules and messages, exit code 70 (since 2026-12-08); in the engine every number is a 32-bit float | [above](#the-same-text-the-same-numbers); a script's `try` does not catch a panic |
| `x as T` (numbers, `char`, `bool`, `string`) | yes | yes (since 2026-12-08), the same conversions in `okayscript script`; a number or `char` `as string` or `as bool` is OS2016 there too since 2026-12-10 (design note 193) | `(int)x` is the script's older spelling; `int(x)` makes a zero natively and is OS2005 in `okayscript script` since design note 193 (the engine's scripts still convert with it) |
| `$"..{x}.."` interpolation | yes | yes | `okayscript script` writes the native marks (`{v:X8}`, `+`, `0`, a width, `.N`) as programs do since 2026-12-12 (design note 220); a spec outside that set (`{hp:.1f}`, `{name:>8}`) is the script's older `format` spec |
| Slices `s[a..b]`, `s[a..]`, `s[..b]` | yes: text, arrays, slices, List | `okayscript script`: text (`string_view`) since 2026-12-12 (design note 223), with the same panics off a character's start or past the end, and OS2023 for a constant range that runs backwards; a slice of an array or a List is refused (programs only), and a slice of a `string` (a local, a field or a parameter) is OS2012 as natively (design notes 225, 227) | |
| `struct K : Equality, Hashing, Ordered, Copying, Text` (methods made from the fields) | yes | `okayscript script`: yes since 2026-12-12 (design note 224), the same answers, hashes and text; before, such a struct was not read as a struct at all | [Structures and Objects](Structures-and-Objects#made-from-the-fields-equality-hashing-ordered-copying-text) |
| Typed variables `int`, `long`, `string` ... | yes, required | yes, optional; in `okayscript script` a value of known type that the native compiler would not put there (`int i = l` for a long, `long x = d` for a double, a `char` beside a number) is refused before the script runs since 2026-12-10 (design note 190) | [Data Types and Variables](Data-Types-and-Variables) |
| A variable with no value is set before it is read (OS2007) | yes | `okayscript script`: yes since 2026-12-10 (design note 145), before the script runs; in the engine an unset name reads as nothing | [Data Types and Variables](Data-Types-and-Variables#used-before-set) |
| Numbers of two kinds mixed (`long + double`, `unsigned + int`, `1 == 1.0`), `1 < 2 < 3`, a number as a condition, one function name twice | refused while compiling (OS2012, OS2002, OS2004) | `okayscript script`: refused before the script runs where the types are known, since 2026-12-10: a name's declaration (design note 147), and a call of the file's function or method, a field, a `var`'s value and `as` (design note 190); a value of unknown type (a call of an untyped function, a library call) is not checked yet; in the engine, as before (the last function wins, a number is a condition) | [Data Types and Variables](Data-Types-and-Variables) |
| `{ .. }` as a statement (a block of its own) | yes | yes since 2026-12-10 (design note 192; before, it was read as a map literal) | |
| A `ref` local, `ref var r = xs[i]` | yes | not yet: refused with a message (design note 192; before, `r` was a copy) | keep a copy and write it back |
| `List<T?>`, `Map<K, V?>` | yes | `okayscript script`: yes since 2026-12-10 (design note 192; before, a parse error) | |
| A block is a scope; no name hides another (OS2004) | yes | `okayscript script`: yes since 2026-12-10 (design note 144), the same messages, before the script runs; in the engine a second `var x` sets `x` again and a block's names stay after it | [Data Types and Variables](Data-Types-and-Variables#variables); a function may reuse the top level's names on both sides |
| `var`, `let`, `const` | `var` (type worked out), `const` | `var`, `let`, `const`; in `okayscript script` a `var` keeps the type of its first value when the reader knows it (`var x = 1` then `x = 2.5` is OS2002, as natively; design note 190) | `let` is not a word in programs (OS2001) |
| `struct` (values) | yes | `okayscript script`: a value since 2026-12-10, copied where it is assigned, passed, returned or stored (its struct fields too), as natively; in the engine, shared like a class | [Structures and Objects](Structures-and-Objects); natively a parameter or a `foreach` name cannot change a struct (OS2006), a script may |
| `class`, `constructor`, `destructor` | yes (`P(3)`) | yes: `P(3)` since 2026-12-10, and still `new P(3)` | with no constructor, `P(1, 2)` and `P(y: 2)` fill the fields on both sides (a field with no starting value must be given) |
| `public` / `private` on members | enforced while compiling (OS2190) | enforced while running | |
| Properties `get` / `set` | yes | yes | [Structures and Objects](Structures-and-Objects#properties-get-and-set) |
| Generics `<T>`: generic functions, structs and classes, built-in constraints | yes | `okayscript script`: yes since 2026-12-10 (design note 153), the same answers and refusals; checked when the call runs | [Functions and Control Flow](Functions-and-Control-Flow#generic-functions): not yet in the VM: types from where the result goes, a generic as a value, `const` type parameters |
| `interface` | yes | `okayscript script`: yes since 2026-12-10 (design note 156): methods, defaults, extending, `is`, `as`, constraints | [Structures and Objects](Structures-and-Objects#interfaces) |
| `extend` | yes | no | |
| `ref` parameters, `F(ref x)` | yes | yes since 2026-12-10 on named functions and methods: the place gets the parameter's last value when the call ends (design note 139); a List or Map parameter without `ref` is read only in `okayscript script`, as natively | before 2026-12-10 refused, and before 2026-12-08 the word was ignored |
| A function's name as a value, `var f = Add` | yes | refused (an error since 2026-12-08; before, it read as `0`) | in a script, wrap the call in a lambda: `(a, b) => Add(a, b)` |
| A parameter of a function type, `(long) => long f` | yes | yes since 2026-12-10 (design note 193; before, a parse error) | a local of a function type is native only |
| Lambdas and closures | yes | yes | a script's closures see later changes; a program's copy or borrow, checked |
| A program's own function or variable named like a library function (`var sum = ..`) | the program's | the program's since 2026-12-10 (design note 140; before, a variable lost to the script library's `sum`, `min`, `abs` ...); a native the host defines comes first | |
| Typed errors `throws` / `try` / `catch` / `finally` | yes (errors are enums); `finally` since 2026-12-12 (a `defer` of the block) | `try`/`catch`/`finally`, throw any value; since 2026-12-10 (design note 182) also `throws E`, `try F(..)` (the error goes on), `F(..) catch v`, and `catch (E e)` gives the enum case; since 2026-12-12 (design note 212) `okayscript script` checks them while reading as natively: a call of the file's function or method that throws needs `try` or `catch` (OS2090), only such a call takes them (OS2094), and its error must go where it is taken (OS2091, OS2092) | still script-only: `catch (e)` without a type and throwing any value; not checked in a script: calls through function or interface values and the library's functions; `F(..) catch return v` is refused in a script |
| `defer` | yes | yes since 2026-12-10 (design note 143), with OS2183, OS2184 and (for views and lambdas) OS2185 and OS2186 since design note 146; moves of what it uses (OS2185) and pattern names that point into a struct (OS2186) since design note 192 | [Memory Management](Memory-Management) |
| `if (c) a else b` as a value, `panic(text)` | yes | yes since 2026-12-10 (design note 143); any text, not only a literal, on both sides since 2026-12-12 (design note 211) | |
| `yield` generators | no | yes | |
| `async function`, `await` | yes (worker threads) | yes (one thread, its own scheduler) | [Multithreading and Async](Multithreading-and-Async#async-and-await) |
| Events `event`, `emit`, `+=`, `-=` | yes | yes | [Structures and Objects](Structures-and-Objects) |
| Threads `spawn`, `Mutex`, `Channel`, `thread.Gather` | yes | no | [Multithreading and Async](Multithreading-and-Async) |
| `List<T>`, `Map<K, V>` | yes (`Push`, `Set`, `Length()`) | lists `[1, 2]` and maps `{"a": 1}`: every native List method (`Push`, `Pop`, `At`, `Insert`, `RemoveAt`, `Swap`, `Reserve`, `Resize`, `Fill`, `Reverse`, `Copy`, `IndexOf` as a `long?`; since 2026-12-12, design note 214), and `Add`, `Count` beside them | [Arrays and Collections](Arrays-and-Collections) |
| Queries (`Keep`, `Convert`, `Total` ...) | yes | lists have `map`, `filter`, `reduce`, `find` | |
| Library modules `import okay.math` ... | every module | `okayscript script` (since 2026-12-10): `okay.math`, `okay.text`, `okay.base64` (the whole-text functions, since 2026-12-12), `okay.random`, `okay.time`, `okay.json` (`Write`), `okay.log`, `okay.sync` (`Atomic`, since 2026-12-12), `okay.csv`, `okay.ini`, `okay.toml`, and on the command line `okay.fs`, `okay.os`, `okay.os.cmdline`; the prelude's `Set<T>()`; the same names and answers; in the engine, no | [below](#library-modules-in-scripts) |
| `okay.json`, `okay.binary` from a type's fields | yes | `json.Write` of numbers, text, lists and maps only | [Standard Library Reference](Standard-Library-Reference#okayjson) |
| `dynamic`, `ParseJson`, `JsonError` | yes | `okayscript script` since 2026-12-12 (design note 236): the same kinds, operators, methods, JSON text and `ParseJson` mistakes (line, column, words); the ownership checks (OS2006, OS2057, OS2058) and `List<dynamic>` since design note 241 | [Data Types and Variables](Data-Types-and-Variables#dynamic-values-whose-kind-is-known-while-running) |
| Files, folders, processes | yes (`okay.fs`, `okay.os`) | command line only (`import okay.fs`, `okay.os` since 2026-12-10, without File handles or processes); never in the engine | |
| Network | yes (`okay.net`) | no | [Standard Library Reference](Standard-Library-Reference#okaynet) |
| C functions (`extern "C"`, `export "C"`) | yes | no | [Native Library Interoperability](Native-Library-Interoperability) |
| `unsafe`, pointers | yes | no (the word is ignored, with a note) | |
| `when` blocks per OS or build | yes | no | |
| `import` | `import okay.math`, other module files | `import "file.okay" as name` (beside the importing file, then on `OKAYSCRIPT_PATH`: [Projects and Packages](Projects-and-Packages#libraries-outside-the-programs-folder-okayscript_path-and-library_paths)), and the library modules [below](#library-modules-in-scripts); not in the engine | a script accepts `import okay.async` (nothing to load: async is built in); a library module the VM does not have (`import okay.fs`) stops the script at the import, naming the ones it has; any other `import name` is refused |
| Engine calls (`Okay.Transform`, `on_update` ...) | no | yes, in the engine | `docs/scripting/okay_api.md` |
| Hot reload while the game runs | no | yes | |
| Debugger | gdb can follow the stack | breakpoints and stepping in the editor and `--debug` | |

## Library modules in scripts

`okayscript script` has the parts of the standard library a game script uses, under the native names (design notes 178
and 182, tracker row U-16): `import okay.math`, `okay.text`, `okay.random`, `okay.time`, `okay.json`, `okay.log`,
`okay.csv`, `okay.ini` and `okay.toml`, and the prelude's `Set<T>()`; the command line's scripts also have `okay.fs`,
`okay.os` and `okay.os.cmdline`. The same program prints the same through `okayscript run` and `okayscript script`:

```okayscript vm
import okay.math
import okay.random
import okay.time
random.Rng dice = random.Rng(2026)
long total = 0
for i in 0..100 {
    total += dice.Between(1, 6)
}
print(total)
print(math.Sqrt(2.0))
print(math.Clamp(15, 0, 10))
print(time.FromUnix(1700000000).Iso())
print("banana".CountOf("an"))
```

```output
335
1.4142135623730951
10
2023-11-14T22:13:20Z
2
```

Functions that can fail and `ref` parameters work as natively: `F(..) catch v` gives v when F throws, `try F(..)` passes
the error on to the `catch` around it, and `catch (E e)` gets the error's case:

```okayscript vm
import okay.text
import okay.time
print("42".ParseLong() catch -1)
print("4x".ParseLong() catch -1)
try {
    long n = try text.ParseLong("99999999999999999999")
    print(n)
} catch (text.ParseError e) {
    print(e)
}
string bytes = string("")
print(text.HexDecode("4f4b", ref bytes))
print(bytes)
time.DateTime t = time.DateTime()
print(time.ParseIso("2026-12-10T08:30:00+01:00", ref t))
print(t.Iso())
```

```output
42
-1
OutOfRange
true
OK
true
2026-12-10T07:30:00Z
```

What a script has of each, with the native rules (the [Standard Library Reference](Standard-Library-Reference) gives
each function):

| Module | In a script |
|---|---|
| `okay.math` | `PI`, `TAU`, `E`, `INF`, `NAN`; `Sqrt`, `Floor`, `Ceil`, `Trunc`, `Round`, `RoundEven`, `Abs`, `Min`, `Max`, `Clamp`, `CopySign`, `Fmod`, `Hypot`, `Exp`, `Exp2`, `Log`, `Log2`, `Log10`, `Pow`, `Sin`, `Cos`, `Tan`, `Asin`, `Acos`, `Atan`, `Atan2`, `Sinh`, `Cosh`, `Tanh`, `Asinh`, `Acosh`, `Atanh`, `Cbrt`, `Expm1`, `Log1p`, `Erf`, `Erfc`, `Gamma`, `LogGamma`, `Fma`, `Ldexp`, `NextAfter`, `IsNan`, `IsInf`, `IsFinite`. A whole number where a float is wanted stops the script (natively it is refused, OS2002) |
| `okay.text` | `Find`, `FindLast`, `Contains`, `StartsWith`, `EndsWith`, `CountOf`, `Trim`, `TrimStart`, `TrimEnd`, `Split`, `Lines` (a list of pieces), `Replace`, `Repeat`, `ToUpper`, `ToLower`, `CharCount`, `HexEncode`, `PercentEncode`, `ParseLong`, `ParseDouble`, `ParseHex` (they throw `text.ParseError`), `ParseI64`, `ParseF64`, `HexDecode`, `PercentDecode` (`ref`), `AlignLeft`, `AlignRight`, `AlignCenter`, `GroupDigits`; since 2026-12-12 (design note 222) `ParseF64Status`, `ParseF32`, `ParseF32Status`, `ReadF64Prefix`, `ReadF32Prefix`, `ReadI64Prefix`, `ReadU64Prefix`, `ByteRange`, `IsValidUtf8`, `Chars`, `AppendUtf16`, the character classes (`IsDigit`, `IsLetter`, `IsSpace` ...), `UpperChar`, `LowerChar`, `DigitOf`, `HexDigitOf`, and `foreach (c in text)` walks its characters as natively; each is also a method of text (`s.CountOf(t)`), as natively. `string(s)` makes a string; `s.AsStr()` and `s.Copy()` give the text; a list's `xs.Join(", ")` |
| `okay.random` | `random.Rng(seed, stream)` and its methods: `Seed`, `NextUInt32`, `NextUInt64`, `Value`, `ValueDouble`, `RangeF32`, `RangeF64`, `RangeI32`, `RangeI64`, `Between`, `Below`, `Below64`, `Bool`, `Chance`, `Gaussian`, `Pick`, `Shuffle`, `ShuffleList`, `WeightedIndex`, `Fork`, `ForkNamed`, `Equals`, `GetState`, `SetState` (on a list of bytes: `buf.Items()`): the same numbers for the same seed |
| `okay.time` | `IsLeapYear`, `DaysInMonth`, `DaysFromCivil`, `FromDays`, `FromUnix`, `FromUnixNs`, `DateTime()`, the fields (`t.year` ...) and `UnixSeconds`, `UnixNs`, `Weekday`, `DayOfYear`, `Valid`, `Iso`, `HttpDate`, `Format(pattern)`; `ParseIso(s, ref t)` |
| `okay.json` | `Write` of `bool`, numbers, text, lists and `Map<string, T>` (a script's map writes its keys in text order) |
| `okay.collections` | `import okay.collections` (with `as c`: `c.List<T>`, `c.Deque<T>()`) gives the prelude's collections below (since design note 242) |
| `okay.sync` | `Order`, `Fence`, `Atomic<T>(v)` and its `Load`, `Store`, `Exchange`, `CompareExchange`, `Add`, `Sub`, `And`, `Or`, `Xor` (since 2026-12-12, design note 239); not the kinds that need threads (`Mutex`, `Channel` ...) |
| `okay.log` | `log.Level`, `LevelName`, `log.Logger(level)` and `SetLevel`, `WithTimes`, `ToStdout`, `Enabled`, `Line`, `Log`, `Debug`, `Info`, `Warning`, `Error`; on the command line `ToFile(file, rotateAtBytes, keepFiles)` |
| `okay.csv`, `okay.ini`, `okay.toml` | csv `Read`, `Write`, `AppendField`, `AppendRow`; ini `Read`, `ini.Ini()` and `Set`, `Has`, `Get`, `Remove`, `Sections`, `Keys`, `Write`; toml `Read` (the document as maps and lists: `cfg["window"]["size"][0] as long`) and `Write` (keys in sorted order); each `Describe(e)` of its `ReadError`, with the same line, column and reason |
| `okay.fs`, `okay.os`, `okay.os.cmdline` (command line only) | fs `ReadAll`, `WriteAll`, `Append`, `Stat`, `Exists`, `IsDir`, `MakeDir`, `MakeDirs`, `Remove`, `RemoveAll`, `Rename`, `ListDir`, `Copy`, `TempDir`, `MakeTempDir`, `Walk`, `Join`, `FileName`, `Parent`, `Extension`, `IsSeparator`, `IsAbsolute`, `Normalize`, `Absolute`, `Relative`; os `Args`, `Env`, `MonotonicNs`, `UnixTimeNs`, `CurrentDir`, `SetCurrentDir`, `ErrorText`, `IoError`; cmdline `Split`, `Join`, `AppendArgument`, `ParseIntStrict`, `ParseFloatStrict` and `CommandLine` with all its methods |
| `Set<T>()` | `Add`, `Has`, `Remove`, `Clear`, `Length`, `IsEmpty`, `Copy`, `Equals`, `Union`, `Intersection`, `Difference`, `SymmetricDifference`, `IsSubsetOf`, `IsDisjoint` |
| `Deque<T>()`, `PriorityQueue<T>()`, `PriorityQueueBy<T>(before)`; a list's `PartialSort`, `PartialSortBy`, `Join`; `LowerBound`, `UpperBound`, `BinarySearch` on `xs.Items()` | the native methods and panics; the heaps take the native steps, so equal items come out in the same order (`SortedMap` and `SortedSet` are not in scripts yet) |

Where they still differ:

- A `Rng`, a `DateTime` and an `fs.Info` are copied where they are assigned, as natively (since design note 182). A
  `Logger`, a `Set`, an `Ini` and a `CommandLine` stay shared in a script; natively they move where they are assigned,
  so no program the compiler accepts can tell the difference.
- `okay.math`'s functions in a script give a program's bits: the exact ones (`Sqrt`, `Floor`, `Fma`, `Ldexp` ...) are
  the C++ library's, which rounds them correctly, and the others run okay.math's own compiled code (design note 235).
  A build that cannot make that code (MSVC, macOS, the web) uses the C++ library for them, which can be 1 ulp apart.
- A plain `Map<K, V>` is walked in its keys' sorted order in a script and in the order of its table's slots in a
  program (design note 236): a program that prints a Map's keys sorts them first. A `dynamic` map keeps the order its
  keys were added in on both sides.
- `json.Read<T>` is not in scripts: a script has no explicit type arguments yet.
- A TOML document's maps give their keys sorted in a script; okay.dynamic keeps the order they were written in.
- okay.fs's `File` handles, `CreateTemp`, `os.Run` and the processes are not in scripts. Any other module (`okay.hash`,
  `okay.net` ...) stops the script at its `import`, naming the ones it has.
- A struct with a destructor ends at its block's end natively, in reverse order of the declarations and between the
  `defer`s; in a script it ends later, so the lines a destructor prints can come in another order (design note 242).
- Of the native compiler's own test programs, 131 of 475 give the same output under `okayscript script` (design note
  242); the others stop at a library module, `unsafe` code, a library struct's literal (`time.DateTime { .. }`), a
  `ref` result, an attribute or an array slice, which scripts do not have yet.

## Side by side: the same job both ways

### A class

A compiled class makes its object with `Counter()`; a method that changes a field takes `ref this`.

```okayscript run
class Counter {
    long count
    public function Add(ref this, long n) -> long {
        count += n
        return count
    }
}
Counter c = Counter()
c.Add(2)
print(c.Add(3))
```

```output
5
```

A script class makes its object with `new`, and members are private unless they say `public`.

```okayscript vm
class Counter {
    public var count = 0
    public function Add(n) {
        count += n
        return count
    }
}
var c = new Counter()
c.Add(2)
print(c.Add(3))
```

```output
5
```

### A list

```okayscript run
List<long> xs = List<long>()
xs.Push(3)
xs.Push(1)
xs.Push(2)
print(xs.Sorted())
print(xs.Length())
```

```output
[1, 2, 3]
3
```

```okayscript vm
var xs = [3, 1, 2]
xs.sort()
print(xs)
print(xs.Count)
```

```output
[1, 2, 3]
3
```

### async and await

In a compiled program a task runs on a pool of worker threads. The program imports `okay.async`, and outside an async
function `t.Wait()` waits for a task.

```okayscript run
import okay.async

async function Slow(long x) -> long {
    await async.Delay(5)
    return x * 10
}

async function Both() -> long {
    var a = Slow(1)
    var b = Slow(2)
    long x = await a
    long y = await b
    return x + y
}

print(Both().Wait())
```

```output
30
```

In a script, tasks take turns on the script's own thread. `delay(ms)` needs no import, and `await` may stand inside an
expression. The top level waits with `t.Wait()`, as a program does (`await` there is OS2202 since 2026-12-12, design
note 238; the engine's game scripts keep `await` at their top level).

```okayscript vm
async function Slow(x) {
    await delay(5)
    return x * 10
}
async function Both() {
    var a = Slow(1)
    var b = Slow(2)
    return await a + await b
}
print(Both().Wait())
```

```output
30
```

### Events

```okayscript run
struct Door {
    public event Opened(int by)
    public function Open(ref this, int who) {
        emit Opened(who)
    }
}
function Greet(int by) {
    print($"opened by {by}")
}
Door d = Door()
d.Opened += Greet
d.Open(7)
d.Opened -= Greet
d.Open(8)
print(d.Opened.Count())
```

```output
opened by 7
0
```

```okayscript vm
class Door {
    public event Opened
    public function Open(who) {
        emit Opened(who)
    }
}
function Greet(by) {
    print("opened by " + by)
}
var d = new Door()
d.Opened += Greet
d.Open(7)
d.Opened -= Greet
d.Open(8)
```

```output
opened by 7
```

## Game scripts in the engine

A script on an object is a game script. The engine calls its hook functions by name: `on_start()` once, then
`on_update(dt)` every frame, and others such as `on_hit_begin`. In a script:

- write to the editor's Console with `Okay.log(...)` (the command line's `print` is not in the engine);
- reach the engine with `Okay.*` (`Okay.Transform.move_by(vec3(1, 0, 0))`); the list is `docs/scripting/okay_api.md`;
- top-level variables are the script's settings, shown in the Inspector;
- `async` tasks run once a frame, after `on_update`, and `delay(ms)` counts **game time**: it stops while the game is
  paused and follows the time scale ([Tasks in engine scripts](Multithreading-and-Async#tasks-in-engine-scripts));
- a task's error that nobody awaits shows in the Console as `OkayScript task: line N: message`;
- there is no file, process or network access, and `import` is a run-time error that says so;
- saving the file while the game runs swaps the new version in (hot reload) and keeps the settings.

**Try it on Windows:** open `examples\okayscript_async\hopper.okayscene` in the editor (`Tools\OkayEngine.exe`) and
press **Play**. The orange cube hops one unit to the right every second of game time, and the Console prints
`[script] landed: hop 1`, `landed: hop 2`, and so on. Pause the game and the hops stop. Its script is
`examples\okayscript_async\hopper.okay`. The same steps are in `docs/try_it.md` (row async-events).

## Both kinds in the Script Editor

**Experimental** (2026-12-08, not yet tried in the real editor window). The Script Editor (in the editor, and the
`OkaySpaceScriptEditor` program) tells the kinds of `.okay` file apart by their text, and shows the kind at the top
right ("Run as"), where it can be changed for one file:

| Kind | How it is recognised | Its errors and completion | Run (F5) | Run > Build |
|---|---|---|---|---|
| Game script | hook functions (`on_start`, `on_update`) or `Okay.` | the script VM's checker | a test scene for some frames | - |
| Program | top-level statements, or a `main` | the compiler, through `okayscript lsp` | `okayscript run` | `okayscript build` |
| Module | a `module name` line and no `main` | the compiler, through `okayscript lsp` | `okayscript check --emit obj` | `okayscript build --emit obj` |

The compiler is looked for in the Run page's setting, beside the editor, in its `Tools` folder, then on PATH. When it is
not found, the status line says so once with where it looked; programs then get the script checker's errors and module
files get none. File > New OkayScript Program and New OkayScript Module make a starter file of each kind.

The language server checks every file as a program, so a correct module gets OS2014 ("nothing to run"); the Script
Editor leaves that one out for module files. Its hover answers only for a file with no mistakes, and not yet for the
standard library's functions.

## Engine systems written in OkayScript

Some parts of the engine itself are written in OkayScript and compiled into the engine when it is built
(`cmake/OkayScriptSystems.cmake`; the list is `docs/status/okayscript_migration.md`). Each such system is a compiled
module built with `--release` and `--emit obj`, linked into the engine, and it keeps its C++ version as a fallback
until it is retired. A build that cannot compile OkayScript (for example with MSVC) uses the C++ versions and says so
once. These are not game scripts: they are part of the engine, and a person making a game does not see them.

## Moving old scripts forward: okayscript migrate

OkayScript's syntax changed in 2026-12 (type names such as `i32` became `int`, `void F()` became `function F()`,
`std.` became `okay.`). `okayscript migrate <project folder>` upgrades a project's `.okay` files and the scripts inside
its scenes and prefabs: it first shows a report and changes nothing, `--apply` makes a backup and then upgrades, and a
second run changes nothing. The editor offers it when a project with old scripts opens (File > Project Upgrade... >
Upgrade scripts). Details: [Compiler Commands and Options](Compiler-Commands-and-Options#okayscript-migrate) and
[C++ to OkayScript Migration Guide](Cpp-to-OkayScript-Migration-Guide).

## One language later

Today there are three readers of OkayScript-like text: the native compiler, the script VM and the engine's older
typed front end (now the base of the engine's C# interpreter). The plan (`docs/status/duplicates_script_render.md`)
makes them one, in five steps:

1. **One lexer** (the part that cuts text into words and numbers): **done** (2026-12-05, #1576). The VM, the native
   compiler and the engine's front end all read with `okayscript/src/Lexer.cpp`; the engine's own lexer was deleted.
   A test of the old and new lexers on 3.3 million texts found no difference, so nothing you write reads differently.
2. **One parser**: **Planned**.
3. **One checker** (the native one, for scripts too): **Planned**; the engine side is prepared.
4. **One run-time with typed numbers in scripts**, which ends the "same text, different results" table above:
   **Planned**.
5. **One engine API** for every script language: **Incomplete** (the list of what each VM built-in maps to is made:
   `docs/scripting/vm_builtin_coverage.md`).

Until step 4, keep the two ways apart: write the command, and do not expect a script's numbers to act like `int`.

Along the way, the two sides are held to one meaning where they already share one. Since 2026-12-08 a set of programs
(`okayscript/native/tests/both/`, run by `okayscript/native/build.sh --test`) goes through `okayscript run` and
`okayscript script`: 75 must print exactly the same, 16 must be refused by both at the same line, and 4 that only the
compiled side has must be refused by the script VM with a line and column instead of being misread. The same day the
script VM stopped five silent wrong answers: a name nothing declared, an unknown escape, an ignored `ref`, a
function's name read as `0`, and `import name` read as a variable are now errors.

## Sources

- The commands: `okayscript/native/src/Driver.cpp`, `okayscript/cli/main.cpp`.
- The script language: `docs/scripting/okayscript.md` (the script guide), `okayscript/src/` (lexer, parser, bytecode
  compiler), `okayscript/include/okayscript/detail/` (the machine).
- Design notes: `docs/scripting/okayscript_systems_design.md` sections 65 (programs without `main`, the command picks
  the way), 73 (async and events in both), 74 (script tasks in the engine).
- The plan for one front end: `docs/status/duplicates_script_render.md`.
- Engine systems: `cmake/OkayScriptSystems.cmake`, `docs/status/okayscript_migration.md`.
- Every example on this page is run by `scripts/wiki_examples.py`: the `run` blocks with the native compiler, the `vm`
  blocks with `okayscript script`.
