# AI Developer Guide

A dense, exact guide for an AI agent (or a hurried developer) that must write correct OkayScript, or change the
OkayScript compiler, standard library or this wiki. It states the grammar in short form, the rules that most often
cause a refusal (with the error code and the real message), the idioms that work, how to verify every change, where
each part lives, and the permanent rule for keeping this wiki true. Every program on this page was compiled and run
with the real compiler on 2026-12-04. When this page and the compiler disagree, the compiler is right: fix the page.

**Contents**

- [First: which OkayScript](#first-which-okayscript)
- [Program skeleton](#program-skeleton)
- [Grammar summary](#grammar-summary)
- [Semantics you must know](#semantics-you-must-know)
- [The mistakes that cost the most (with error codes)](#the-mistakes-that-cost-the-most-with-error-codes)
- [Idioms that work](#idioms-that-work)
- [What does not exist (do not write it)](#what-does-not-exist-do-not-write-it)
- [How to verify OkayScript you wrote](#how-to-verify-okayscript-you-wrote)
- [Where things live](#where-things-live)
- [Changing the compiler or the standard library](#changing-the-compiler-or-the-standard-library)
- [Keeping the wiki true](#keeping-the-wiki-true)
- [Checklist before you report done](#checklist-before-you-report-done)
- [Sources](#sources)

## First: which OkayScript

There are two languages under one name. Decide which one you are writing before anything else. Since 2026-12-05 the
**command** decides, not the file (design note 65).

| | Native program or module (this wiki) | Script (engine game scripts) |
|---|---|---|
| Typed | yes, static types, checked before running | no, dynamic values |
| Runs with | `okayscript run f.okay` / `build` / `check` (native code) | `okayscript script f.okay` (the bytecode VM) |
| Files | a program file (no `module` line, top-level statements) or a module file (`module name`, declarations only) | no `module` line |
| Docs | this wiki | `docs/scripting/okayscript.md` |

`okayscript f.okay` (no command) is `okayscript script f.okay`: the dynamic VM runs it with different meanings (no
integer widths, no overflow checks, `7 / 2` is `3.5`, top-level variables are globals) and may print a different
answer without an error. Always write the command: `run`, `build` or `check` for native code.

## Program skeleton

```okayscript run
import okay.math

// A function: `function`, the name, the parameters, then `->` and the result type.
function Square(long x) -> long {
    return x * x
}

long n = 12
print(Square(n))
print(math.Sqrt(2.0))
```

```output
144
1.4142135623730951
```

- A program file has no `module` line and no `main`: its top-level statements run in written order, mixed with
  declarations in any order. A top-level `return n` (an `int`) is the exit code; `throw`/`try` work at the top level.
  A function cannot use a top-level variable (OS2112): pass it, or make it `const`. An explicit `function main()`
  (no parameters, nothing or `int`) is allowed instead of top-level statements, never with them (OS2110).
- A file that is imported is a module file: first line `module name` (dotted names allowed: `module game.physics`),
  declarations only (a statement there is OS2111). One module per file. A program that needs mutable module
  variables shared by its functions is written as a module file with `function main()`.
- Command-line arguments come from `okay.os`'s `os.Args()`.
- The prelude (`okay.core`, imported into every module) gives `print`, `List`, `Map`, `Box`, `string`, `string_view` helpers,
  `ParseI64`, `ParseF64`, `LiveBlocks`.

## Grammar summary

The real grammar is the parser (`okayscript/native/src/ModuleParser.cpp`); this is a faithful short form. `{x}` means
zero or more, `[x]` optional.

```text
file       = program | module
program    = { import } { item | stmt }                          // no `module` line: the stmts are main's body
module     = "module" path NEWLINE { import } { item }           // declarations only
import     = "import" path [ "as" ident ]                       // okay.math, geo, okay.arch.linux_x64 as sys
item       = [ vis ] ( func | struct | class | enum | interface | const | global | alias | assert )
assert     = "const" "assert" "(" expr [ "," string ] ")"       // checked while compiling (OS2262); also a stmt
alias      = "type" ident [ "<" ident { "," ident } ">" ] "=" type   // another name for a type, not a new type
vis        = "public" | "internal" | "private"                  // members: private by default; top level: the module
           | extend | when
           | "extern" "\"C\"" "{" { signature } "}"             // only with --emit obj
           | "export" "\"C\"" func                               // linux-x64 programs, or --emit obj
func       = [ "unsafe" ] "function" ident [ "<" tparam { "," tparam } ">" ]
             "(" [ param { "," param } ] ")" [ "->" [ "ref" ] type ] [ "throws" type ] block   // no "->": no result
ctor       = "constructor" "(" [ param { "," param } ] ")" block   // in a struct or class; no "this", no result
dtor       = "destructor" "(" ")" block                            // in a struct or class; runs when the value ends
tparam     = ident [ ":" ident { "+" ident } ]                   // T, T: Shape, T: Shape + Named
param      = [ "ref" | "own" ] type ident [ "=" expr ]          // default values allowed
           | [ "ref" ] "this"                                    // first parameter of a method
struct     = "struct" ident [ tparams ] [ ":" ident { "," ident } ] "{" { member } "}"
class      = [ "shareable" ] "class" ident [ tparams ] [ ":" interfaces ] "{" { member } "}"
member     = [ vis ] ( field | func | ctor | property ) | dtor   // a destructor takes no visibility word
field      = [ "weak" ] type ident [ "=" expr ]                  // fields may be separated by ";" on one line
property   = type ident "{" { [ vis ] ( "get" ( block | "=>" expr ) | "set" block ) } "}"   // `value` in set
enum       = "enum" ident [ tparams ] "{" case { "," case } [ "," ] "}"
case       = ident [ "(" type ident { "," type ident } ")" ] [ "=" number ]
interface  = "interface" ident [ tparams ] [ ":" type ] "{" { signature | func } "}"   // a func is a default body;
                                                                 // one base only: interface Solid : Shape
extend     = "extend" type [ ":" type { "," type } ] "{" { func } "}"   // methods (and interfaces) for a struct or class
when       = "when" cond "{" { item } "}" { "else" "when" cond "{" { item } "}" } [ "else" "{" { item } "}" ]
cond       = ( "os" | "arch" ) ( "==" | "!=" ) ident | "release" | "debug" | "!" cond | cond ( "&&" | "||" ) cond
           | "(" cond ")"                                      // os: linux windows; arch: x64 arm64
const      = "const" [ type ] ident "=" expr
global     = [ "threadlocal" ] type ident [ "=" expr ]           // a module variable
type       = prim
           | ident [ "<" type { "," type } ">" ]                 // struct, class, enum, interface, List<T>...
           | path "." ident                                      // a type of another module: sync.Mutex<long>
           | type "[" number "]"                                 // fixed array, at most 1 MiB
           | type "[" "]"                                        // slice (a view: pointer and length)
           | type "?"                                            // optional: Has(v) or None
           | "ptr" "<" type ">"                                  // raw pointer
           | "(" [ type { "," type } ] ")" "=>" type [ "throws" type ]   // function value
prim       = "signed" "char" | "short" | "int" | "long"                  // 1, 2, 4, 8 bytes, signed
           | "unsigned" ( "char" | "short" | "int" | "long" )             // 1, 2, 4, 8 bytes, unsigned
           | "float" | "double" | "bool" | "char" | "string_view" | "string"  // char: 4 bytes, one Unicode scalar
                                    // anything else (i32, u8, f64, str, String, signed, long long...) is OS2100
stmt       = ( type | "var" ) ident [ "=" expr ]
           | place ( "=" | "+=" | "-=" | "*=" | "/=" | "%=" | "&=" | "|=" | "^=" | "<<=" | ">>=" ) expr
           | place "++" | place "--"
           | "if" "(" expr ")" stmt [ "else" stmt ]
           | "if" "(" expr "is" ident ident ")" stmt             // look inside an interface value
           | "while" "(" expr ")" stmt
           | "do" stmt "while" "(" expr ")"                       // the body runs at least once
           | "when" cond block { "else" "when" cond block } [ "else" block ]
           | "for" "(" [ stmt ] ";" [ expr ] ";" [ stmt ] ")" stmt
           | "for" ident "in" expr ".." expr stmt                 // round E6: a range, end not included
           | "foreach" "(" [ "ref" ] [ "var" ] ident [ "," [ "ref" ] [ "var" ] ident ] "in" expr ")" stmt
                                                     // arrays, slices, string_view, List, Map (key, value), ranges,
                                                     // walks with Next(), queries; `ref`: change the item in place
           | "ref" ( "var" | type ) ident "=" place                // round E6: a name for a place
           | "var" "(" ident { "," ident } ")" "=" expr            // round E6: take a tuple apart
           | "switch" "(" expr ")" "{" { "case" expr ":" { stmt } } [ "default" ":" { stmt } ] "}"
           | "match" "(" expr ")" "{" { pattern [ "if" expr ] "=>" ( stmt | block ) } "}"
           | "break" [ ident ] | "continue" [ ident ] | "return" [ expr ] | "throw" expr
           | ident ":" stmt                     // a loop's name: `rows: for ..`, then `break rows` / `continue rows`
           | "try" block "catch" "(" type ident ")" block
           | "unsafe" block | block | call
pattern    = literal | "_" | [ Enum "." ] Case [ "(" ident|"_" { "," ident|"_" } ")" ] | "Has" "(" ident ")" | "None"
expr       = literal | ident | expr "." ident | call | expr "[" expr "]" | expr "[" expr ".." expr "]"
           | unary expr | expr binop expr | expr "as" type | expr "is" type
           | "try" call | call "catch" expr | "spawn" call
           | Type "{" ident "=" expr { "," ident "=" expr } "}"  // struct literal
           | "[" expr { "," expr } "]"                           // array literal
           | [ "own" ] "(" [ [type] ident { "," ... } ] ")" "=>" ( expr | block )   // lambda
           | "&" expr | "*" expr                                 // in unsafe only
call       = expr [ "<" types ">" ] "(" [ [ "ref" | "own" ] expr { "," ... } ] ")"
binop      = || && | ^ & == != < <= > >= << >> + - * / %         // C precedence
literal    = 123 | 0xFF | 0b1010 | 1.5 | 1e3 | 'c' | '\n' | '\u{1F600}' | "text" | true | false
```

Lexical facts: statements end at a newline or `;`; an expression continues over a line break inside brackets or when
the next line starts with a binary operator (not `*`); comments are `//` and `/* */`; no `_` in number literals;
string escapes `\n \t \r \0 \" \' \\ \u{...} \xHH` (`\xHH` is one byte; above `\x7F` only in strings).

## Semantics you must know

| Fact | Detail |
|---|---|
| Integer types | `signed char` `short` `int` `long` (1, 2, 4, 8 bytes) and `unsigned char` `unsigned short` `unsigned int` `unsigned long`; the sizes are fixed on every target (`long` is 64-bit on Windows too). `signed char`/`unsigned char` are numbers, not characters. |
| Type names | exactly the C++ names above plus `float`, `double`, `bool`, `char`, `string_view`, `string`. `i32`, `u8`, `f64`, `str`, `String`, `usize`, `byte`, `uint`, `signed`/`unsigned` alone, `long long`, `short int`, `long double` are refused (OS2100, which names the fix) |
| `char` | one Unicode scalar value (U+0000..U+10FFFF, no surrogates), 4 bytes, unsigned; `'x'` literals; text is UTF-8 |
| Literals | take the type the place needs and must fit (`unsigned char x = 300` is OS2003); with nothing to decide, `int` (integers) or `double` |
| Mixing types | two integers of one signedness widen to the wider type; signed with unsigned, integer with float: write `as` (OS2012) |
| Narrowing | needs `as` (`(300 as unsigned int) as unsigned char` is 44); `long` to `int` without `as` is OS2002 |
| Overflow | `+ - *` and unary `-` panic in a debug build, wrap with `--release`; the operators `+%`, `-%`, `*%` (and `+%=` ..) always wrap (`math.WrappingAdd/Sub/Mul` are OS2109) |
| Division | truncates toward zero (`-7 / 2` is `-3`, `-7 % 3` is `-1`); by zero panics; `>>` on signed is arithmetic |
| Floats | IEEE 754; `print` shows the shortest round-trip text with `.0` for whole numbers (`1000.0`) |
| `print` | one argument (integer, float, bool, char, `string_view`; since round E3 also a `string`, an enum, an array, a `List`, a `Map`, a `T?` and a struct that lists `Text`) and a newline; `print()` prints only the newline; since 2026-12-10 several arguments are written with a space between them, as `print($"{a} {b}")` (the same in the script VM) |
| `string_view` | a borrowed view: pointer and length, UTF-8; `s.length`, `s[i]` is an `unsigned char`, `s[a..b]` a sub-view; `foreach (c in s)` gives `char`s |
| `string` | owned, growable text; `string("x")`, `Append`, `Push(char)`, `AsStr()`, `Length()`; build text with interpolation: `line.Append($"hp={hp} at {x},{y}")` (the same code as the appends by hand), `string t = $"{a:x8} {t:.2}"` (round E5). A `string` is read as its `string_view` where one is wanted |
| Text tools | `s.Find`, `Contains`, `StartsWith`, `EndsWith`, `Trim`, `Split(",")` and `Lines()` in `foreach` (views, no heap), `Replace`, `Repeat`, `ToUpper`, `ParseLong() catch ..` (okay.text, methods of `string_view` and `string`); `list.Join(", ")`; `hash.Fnv1a` (okay.hash) |
| Views | a `string_view` of a `string` cannot be used after the string changes (OS2155), kept longer than it (OS2156) or returned from the function that owns the string (OS2157): take it again after a change, or keep `string(v)` |
| Arrays | `T[N]` by value, `a.length`, bounds-checked; `T[]` slices from `a[i..j]`; no `.Length()` on arrays |
| Structs | values: copied on assignment unless they need cleanup (then they move); laid out in order like C |
| Parameters | plain: lent to read (no copy); `ref`: lent to change (caller writes `ref x`); `own`: moved in (caller writes `own x`) |
| Functions | `function Name(T a, U b) -> R { .. }`; no `->` for no result; `-> ref T` for a place in a parameter; `throws E` after the result. `R Name(..)` (the result type first) is OS2101 |
| Methods | `function` inside the struct, or added later with `extend T { .. }`; first parameter `this` (read) or `ref this` (change); fields named directly |
| Constructors | a struct literal `P { x = 1, y = 2 }` (every field without a starting value set), or `P(args)` running `constructor(params) { .. }` (no `this`: it fills in the new value; one per type) |
| Destructors | `destructor() { .. }` runs at scope end (newest declared first), on overwrite, `break`, `return`; never twice; never called by hand |
| Moves | a value needing cleanup moves on assignment, `own` argument, field store, return; the old name is dead (OS2059) |
| Classes | heap objects with reference counts; copies share the object; `weak` fields read as `T?`; no cycle collector |
| Optional | `T?`; a `T` where a `T?` is wanted is wrapped, `None` alone, `a ?? b`, `a?.b`, `if (x is Has(v))` (native compiler, round E1); also `Optional<T>.Has(v)` / `Optional<T>.None` and `match` |
| Values from branches | `if (c) a else b`, `match (v) { p => value }`, `throw E.X` as a branch; `P(a, b)` for a struct without a constructor; `v with { f = x }`; `F() catch return v` (native compiler, round E1) |
| Made from the fields | `struct K : Equality, Hashing, Ordered, Copying, Text { .. }` makes `Equals` (`==`), `Hash`, `Compare` (`<`, Sort), `Copy` and `AppendText` (print) field by field, the code a person would write; a method written by hand takes its place; a field whose type lacks one is OS2132. `struct V : math.Fieldwise<float>` makes `+ - * /`, unary `-`, Scale, Min, Max, Abs, Clamp and `v[i]`. `==`, Hash, Compare, Copy and print also work on enums with values, `T?`, arrays and List (native compiler, round E3) |
| Reflection while compiling | `import okay.meta`; `when foreach (f in meta.Fields<T>()) { .. f.name .. f.Get(v) .. }` and `meta.Cases<E>()` unroll per field or case; `meta.Make<T>((f) => ..)`, `meta.All`, `meta.TypeName`, `meta.Count`; attributes `@packed`, `@align(16)`, and `attribute name` then `@name(args)` read with `f.Has(@name)`. Enums: `e.Name()`, `E.Count`, `E.Cases()`, `E.FromValue(n)` (an `E?`), `float[E]` arrays indexed by the enum. `const long K = F(5)` runs F while compiling (match, methods, List and string allowed inside) (round E3) |
| Saving and loading | `import okay.json`; `struct S : json.Fields { .. }`, then `json.Write(v)` (text) and `json.Read<S>(text)` (throws `json.ReadError`: line, column, place such as `items[2].count`); a missing key keeps the starting value, a wrong kind or out-of-range value is an error, unknown keys are passed over (`@json(strict)` refuses them); `@json("key")`, `@json(skip)`, `@json(required)`, `@json(names)` on an enum (any other word is OS2141). `import okay.binary`, `binary.Fields`, `binary.Write`/`binary.Read<T>` for our own binary form. Types: bool, numbers, char, string, List, Map<string, T>, T?, plain enums, structs listing Fields, `dynamic` (JSON); others are OS2140 at the field (native compiler, round E4) |
| Generic maths and order | `math.Abs/Min/Max/Clamp/Sin/...` are generics: one name for `float` and `double` (and every number type where it means something); the `...F32` names are OS2120. Constraints the built-in types meet: `Ordered` (prelude), `math.Number`, `math.Integer`, `math.Floating`; `when T == float { } else { }` inside a generic; `Self` in an interface and a type's methods; `<` and `Compare` on `string_view` and `string` (native compiler, round E2) |
| Errors | `function F() -> T throws E` (E: an enum, data of any size allowed); every call needs `try`, `catch value` or a `try { } catch (E e) { }` block; `main`, interface methods and `(T) => R throws E` values may throw; an error leaving `main` ends the program with exit code 1 |
| Panics | bugs (bounds, overflow, divide by zero, missing Map key, `double as long` out of range) print a trace and exit 70; not catchable |
| Module variables | allowed for plain values and `C?` of a class; not for values needing cleanup (OS2060); `threadlocal` per thread |
| Visibility | top-level functions, types and globals are private to their module unless `public` (OS2030). Members (fields, methods, constructors, properties) are **private to their type** unless `public` (everyone) or `internal` (the module): OS2190 names the member and its declaration. So write `public` on what other code uses, including `public constructor(..)`; literals `P { x = 1 }`, `with` and `P(a, b)` set only visible fields; a method that implements an interface is `public` (OS2192); no `protected` (OS2191) |
| Named arguments | `Box(1, depth: 5)`, `Lamp(power: 100, label: "desk")`: after the positional ones, any order, defaults fill the gaps; functions, methods, constructors, generics, `P(w: 1, h: 2)` from the fields; no names for function values or `print` (OS2196); the same code as the positional call |
| Properties | `public double Area { get => w * h }`, `public long Hp { get { return hp } private set { hp = value } }`; read and set like fields (`p.Hp`, `Hp -= 3` inside methods); the accessors are the methods `get_Hp`/`set_Hp` (the same code as calling them); no `{ get; set; }` (OS2199: write a field) |
| `match` | must cover every case or have `_`; a guard `if cond` is allowed |
| Queries (round E6) | `xs.Keep((x) => x > 3).Convert((x) => x * 2).Total()`, `units.CountOf((u) => u.hp > 0)`, `foreach (i, x in xs.Indexed())`, `names.SortedBy((n) => n.Length())`, `items.Grouped((i) => i.kind)`, `words.Joined(", ")`, `(0..n).Convert(..)`, `Iterate(1, (x) => x * 2).First(10)`: compiled into the hand-written loop (no cost); a lambda in a query is one expression (OS2164); a view is walked where written (`var v = xs.Keep(..)` is OS2165: end it with `.ToList()`) |
| Generics with lambdas (round E6) | a lambda given to a generic (or to a `(T) => R` parameter) gets its own copy of the function, called directly; `F: (T) => R` type parameters; methods with their own type parameters `function Map<U>(this, (T) => U f)`; `extend List<T> { .. }` for every List; `interface C : A, B` |
| Tuples, `ref` locals, slices (round E6) | `-> (long, long)`, `var (q, r) = DivMod(a, b)` (no `.0`: OS2162); `ref var x = list.At(i)` names the item (ended when the List changes, OS2059); a slice can be a struct field and a result (of what the caller gave), `list.Items()` is a `T[]` |
| Structured threads (round E7) | `List<R> r = thread.Gather(n, (i) => Work(i))` (results in order), `thread.Each(count, parts, (first, end) => ..)`, `thread.Scope((s) => { s.Start(() => ..) })`: every thread ends before the call returns, so lambdas read the caller's locals in place; they cannot change them (OS2171: use an Atomic/Mutex or Gather's results), a task of `Start` cannot use the Scope lambda's own locals or `s` (OS2173); a lambda that throws makes the call throw the first error in task order after all ended; `spawn () => ..` copies what it uses into a thread that may outlive its caller |
| Interop and safety (round E8) | `export "C" "okay_vec3_" { add = Vec3.Plus, dot = Dot }` makes one C function per entry (a method's `this` by value, `ref this` and `ref` parameters as pointers, a slice as a pointer and a count; null pointers panic); write the code behind it with slices and `ref`, not `ptr<T>` (OS2180, OS2181); `defer stmt` runs at every way out of its block, latest first (for `mem.Free`, C handles), directly in a block (OS2183), it cannot leave itself (OS2184), what it uses cannot move before it runs (OS2185) and cannot be a view (OS2186); `math.Bits(x)` instead of `(&x as ptr<unsigned long>)[0]`; `hash.Fnv1aBytes(bytes)`, `Utf8DecodeAt`/`Utf8EncodeAt` take slices |
| `switch` | integers, chars, enums; no fall-through; `case` values are constants |

## The mistakes that cost the most (with error codes)

The checker stops at the **first** mistake: fix it and check again. Each block below is refused with exactly the code
shown; the `text` block under it is the real first line of the compiler's message (file named `main.okay`).

**1. Changing a List while `foreach` walks it** (round E6 made `foreach` over a List and a Map work; the List is lent
for the loop). Collect the changes and make them after the loop, or walk an index loop.

```okayscript error=OS2006
module m

function main() {
    List<long> l = List<long>()
    l.Push(1)
    foreach (v in l) {
        l.Push(v)
    }
}
```

```text
main.okay:7:9: error OS2006: `l` is walked by the `foreach` on line 6: it cannot be changed inside that loop (its items would move)
```

**2. `for (x in xs)`** does not exist; the C-style `for` takes three parts. Write `foreach (x in xs)`.

```okayscript error=OS1002
module m

function main() {
    int[3] xs = [1, 2, 3]
    for (x in xs) {
        print(x)
    }
}
```

```text
main.okay:5:12: error OS1002: expected the end of the statement, found 'in'
```

**3. Mixing signed and unsigned** (common with `unsigned long` lengths and `long` counters).

```okayscript error=OS2012
module m

function main() {
    long total = 5
    string_view s = "abc"
    print(total + s.length)
}
```

```text
main.okay:6:17: error OS2012: `+` mixes long and unsigned long: convert one side with `as`
```

**4. Changing a parameter.** Parameters are read-only; take `ref` or copy into a local.

```okayscript error=OS2006
module m

function Bump(int n) {
    n = n + 1
}

function main() {
    Bump(1)
}
```

```text
main.okay:4:5: error OS2006: `n` is a parameter: it can be read, not changed (`ref` lends it to be changed)
```

**5. Forgetting `ref` at the call.** The caller must write `ref` too.

```okayscript error=OS2048
module m

function Bump(ref int n) {
    n += 1
}

function main() {
    int x = 1
    Bump(x)
    print(x)
}
```

```text
main.okay:9:10: error OS2048: `Bump` changes this argument: write `ref` before it
```

**6. Using a value after it moved.** A `string`, `List`, `Map`, `Box` or a struct holding one moves on assignment.

```okayscript error=OS2059
module m

function main() {
    string s = string("a")
    string t = s
    print(s.Length())
}
```

```text
main.okay:6:11: error OS2059: `s` was moved on line 5: it cannot be used until it is set again
```

**7. Ignoring a possible error.** Every call of a `throws` function needs `try`, `catch value` or a `try` block.

```okayscript error=OS2090
module m

enum E { Bad }

function F() -> long throws E {
    throw E.Bad
}

function main() {
    print(F())
}
```

```text
main.okay:10:11: error OS2090: `F` can fail with E, and the error cannot be ignored: write `try F(..)` to pass it on, or `F(..) catch value` to use a value instead
```

**8. A function that can end without `return`.**

```okayscript error=OS2008
module m

function Sign(long x) -> long {
    if (x > 0) {
        return 1
    }
}

function main() {
    print(Sign(2))
}
```

```text
main.okay:3:10: error OS2008: `Sign` can reach its end without returning a value
```

**9. A struct literal that leaves out a field** (give the field a starting value, or set it).

```okayscript error=OS2010
module m

struct P { public int x; int y }

function main() {
    P p = P { x = 1 }
    print(p.x)
}
```

```text
main.okay:6:11: error OS2010: field `y` of P is not set (and has no starting value)
```

**10. Using a private member or a private function of another module** (OS2190 for a field, method or constructor
used outside its type: add `public` before it, or `internal` for its module; OS2030 for a top-level name: add
`public`). **11. Indexing a `string_view` gives a byte**,
not a `char` (OS2002 "expected char, found unsigned char"): use `foreach (c in s)` for characters. **12. A data race**: a module
variable used from a `spawn`ed function without a lock or atomic (OS2084). **13. A plain class sent to another
thread** (OS2082: write `shareable class`). **14. `extern "C"` in an executable** (OS2040: build an object with
`--emit obj`, or load the library with okay.dylib). **15. (gone: `print(a, b)` writes both values since 2026-12-10)**. **16. A statement that does nothing**, such as
`x + 1` (OS2013). **17. An array over 1 MiB** (OS2021: use `List<T>`). **18. A raw system call the target lacks**
(OS2031). **19. A lambda that borrows and is kept too long** (OS2064: write `own (..) => ..`). **20. Lending one
variable twice to be changed in one call** (OS2049). **21. A wrapping operator (`+%`, `-%`, `*%`) with only number literals on both sides** types them as `int`
(OS2003 "does not fit in int" for a big one): make at least one side a typed variable. **22. A type name OkayScript does
not have** (OS2100): the names used before 2026-12-04 (`i32` is now `int`, `u8` `unsigned char`, `i64` `long`, `u64`
and `usize` `unsigned long`, `f64` `double`, `str` `string_view`, `String` `string`), and C++ spellings outside the
list (`signed` or `unsigned` alone, `long long`, `short int`, `long double`). The message names what to write.
**23. The result type before the name** (OS2101): `long Add(long a)` is `function Add(long a) -> long` since
2026-12-05 (OS2101), `void Run()` is `function Run()`, and a struct's `Init`/`Cleanup` methods are `constructor(..)` and
`destructor()`. **24. A view used after its string changed** (OS2155), **kept longer than its string** (OS2156) or
**returned from the function that owns the string** (OS2157): take the view again after the change, or keep a copy
(`string(v)`); a class object keeps `string` fields, not views of its caller's text.

The full list of codes with fixes is [Common Errors and Solutions](Common-Errors-and-Solutions). To find the code
for a message in the compiler: `grep -n '"OS2059"' okayscript/native/src/*.cpp`. Every code has at least one test in
`okayscript/native/tests/bad/` whose `.err` file holds the exact first line.

## Idioms that work

```okayscript run
enum ParseError { Empty, Bad }

// Typed error: parse a whole number.
function Parse(string_view s) -> long throws ParseError {
    if (s.length == 0) {
        throw ParseError.Empty
    }
    long v = 0
    if (!ParseI64(s, ref v)) {
        throw ParseError.Bad
    }
    return v
}

struct Stats {
    public long count
    public long total
    public function Add(ref this, long x) {
        count += 1
        total += x
    }
}

// Build text with interpolation; a string prints as it is.
string line = string("sum=")
// Index loop over a List.
List<string_view> words = List<string_view>()
words.Push("10")
words.Push("x")
words.Push("32")
Stats st = Stats { count = 0, total = 0 }
for (unsigned long i = 0; i < words.Length(); i++) {
    st.Add(Parse(words[i]) catch 0)
}
line.Append($"{st.total} of {st.count}")
print(line)
// Map: Has before Get (Get of a missing key panics).
Map<string_view, long> seen = Map<string_view, long>()
seen.Set("a", 1)
if (seen.Has("a")) {
    seen.At("a") += 1
}
print(seen.Get("a"))
// Converting between number types: always `as`.
unsigned long n = words.Length()
long count = n as long
double avg = (st.total as double) / (count as double)
print(avg)
// Wrapping arithmetic on purpose (hashes, random numbers).
// (With only literals on both sides, `*%` reads them as int: give it a typed variable.)
unsigned long basis = 14695981039346656037
unsigned long prime = 1099511628211
unsigned long h = basis *% prime
print(h)
```

```output
sum=42 of 3
2
14.0
12638153115695167455
```

More idioms, each shown working on another page:

- Ownership and cleanup: [Memory Management](Memory-Management).
- Generics with constraints, interfaces, `is`/`as`: [Structures and Objects](Structures-and-Objects).
- Interface default bodies, `extend`, an interface with a base, generic interfaces:
  [Structures and Objects](Structures-and-Objects#default-method-bodies).
- `do`-`while` and `when` (code per OS, CPU or build kind): [Functions and Control Flow](Functions-and-Control-Flow#do-while),
  [when](Functions-and-Control-Flow#when-choices-made-while-compiling).
- Errors with data, from interface methods, lambdas and `main`:
  [Functions and Control Flow](Functions-and-Control-Flow#typed-errors-throws-try-catch).
- Lists, maps, sorting with `SortBy`: [Arrays and Collections](Arrays-and-Collections).
- Threads with `thread.Gather`, `thread.Each`, `thread.Scope`, `spawn`, `Mutex`, `Atomic`, `Channel`, and tasks with `async`/`await`: [Multithreading and Async](Multithreading-and-Async).
- Events (`event`, `emit`, `+=`, `-=`): [Structures and Objects](Structures-and-Objects#events-event-emit-subscribe-and-unsubscribe).
- Calling C and being called from C: [Native Library Interoperability](Native-Library-Interoperability).
- C++ equivalents side by side: [C++ to OkayScript Migration Guide](Cpp-to-OkayScript-Migration-Guide).

## What does not exist (do not write it)

Writing these gives an error; the compiler names a later stage for some of them.

- `for (x in xs)` (use `foreach (x in xs)`; `for i in a..b` is for ranges), `.0`/`.1` on a tuple (OS2162), a query
  view kept in a variable (OS2165), a lambda with statements inside a query (OS2164).
- `_` in numbers, `printf`-style format strings (interpolation `$"..."` with our own marks `x X + 0 width .N`
  is the way, round E5), `s.find`/`startsWith`/`endsWith` (now `Find`, `StartsWith`, `EndsWith`, OS2153).
- `await` inside a larger expression (OS2203: give it its own statement), an async method (OS2201); an interface method with its own type parameters and
  `extend List<long>` for one instance (OS2160). (`do`-`while`, `when`, `extend`, interface default bodies and generic
  interfaces exist since 2026-12-03; `extend List<T>`, interfaces with several bases and methods with their own type
  parameters since round E6.)
- Function overloading, inheritance of fields or code, `virtual`, namespaces (modules instead), macros.
- Template specialization. (`const` generic parameters, `<const unsigned long N>`, exist since 2026-12-10.)
- Throwing from a constructor, a destructor, `export "C"`/`extern "C"` functions, C function pointers or a function started with
  `spawn` (OS2095). (`main`, interface methods, lambdas and function values may throw when their declaration or type
  says `throws E`.)
- Spawning a lambda or a method (OS2080); write a function that takes its value with `own`.
- Arrays over 1 MiB (OS2021).
- `long long`, `short int`, `long double`, `signed`/`unsigned` alone, and the old names `i32`, `u8`, `f64`, `str`,
  `String`, `usize`, `byte`, `uint` (OS2100). `long` is 64-bit everywhere, also where C++ makes it 32-bit (Windows).
- The result type before the name (`long F()`, `void F()`: OS2101), and methods named `Init` or `Cleanup` for the
  constructor and the destructor (OS2101 too, since 2026-12-05): write `function F() -> long`, `function F()`, `constructor(..)`,
  `destructor()`.

## How to verify OkayScript you wrote

```text
JOBS=2 bash okayscript/native/build.sh               # once: builds okayscript/native/build/okayscript
OK=okayscript/native/build/okayscript
$OK check prog.okay                                   # types and rules only; exit 0 or 2 with the first mistake
$OK check prog.okay --target windows-x64              # also check the other targets
$OK check prog.okay --target linux-arm64
$OK run prog.okay                                     # debug build: overflow panics
$OK run --release prog.okay                           # release build: what ships and what is measured
$OK run --no-opt prog.okay                            # must print the same as with the optimizer
$OK build prog.okay --target linux-arm64 -o p && okayscript/native/build/arm64_run p   # ARM64 in the simulator
$OK build prog.okay --target windows-x64 --windows-stand-ins -o w && ./w                 # Windows code via stand-ins
```

For a program that allocates, end `main` with `print(LiveBlocks())` (and `mem.LiveObjects()` for classes, after
`import okay.mem`) and check it prints `0`: that is how the tests prove nothing leaked.

Never trust output you did not see. Copy outputs from real runs.

## Where things live

| What | Where |
|---|---|
| Command line, exit codes | `okayscript/native/src/Driver.cpp` |
| Reading files, imports | `okayscript/native/src/Frontend.cpp` |
| Lexer (shared with the VM) | `okayscript/src/Lexer.cpp`; module fixes in `ModuleParser.cpp` `LexModule` |
| Parser and syntax tree | `okayscript/native/src/ModuleParser.cpp`, `ModuleAst.hpp` |
| Checker (all OS2xxx errors) | `okayscript/native/src/Check.cpp`, `Check.hpp` |
| Lowering to IR | `okayscript/native/src/Lower.cpp` |
| Targets, system call table | `okayscript/native/src/Target.cpp`; Windows layer `WindowsOs.cpp` |
| Language server | `okayscript/native/src/Lsp.cpp` |
| Back end (IR, optimizer, x86-64, AArch64, ELF/PE/COFF) | `tools/okaycodegen/` (shared with okay-cc) |
| Standard library | `okayscript/okay/*.okay`, `okayscript/okay/os/{linux,windows,cmdline}.okay` (built into the compiler) |
| Tests | `okayscript/native/tests/`: `run/`, `panic/`, `bad/`, `interop/`, `math/`, `compare/`, `bench/`, `lsp/`, `fuzz/` |
| Self-hosted lexer | `okayscript/native/selfhost/lexer.okay` |
| VS Code extension | `tools/okayscript-vscode/` |
| Design and history | `docs/scripting/okayscript_systems_design.md` (numbered sections; 11 stages, 23.2 gaps) |
| This wiki's source | `docs/wiki/okayscript/*.md`; its checker `scripts/wiki_examples.py`; publishing `.github/workflows/wiki-sync.yml` |
| The script VM | `okayscript/src/`, `okayscript/include/okayscript/`, `okayscript/cli/main.cpp` |

## Changing the compiler or the standard library

Follow the project's rules (`CLAUDE.md`); the ones that matter most here:

1. **Search first** (`python3 scripts/find_existing.py <words>`); extend what exists (rules 19c, 19d). No second copy
   of a helper, no "v2".
2. **Write a failing test first.** A new behaviour gets `okayscript/native/tests/run/NAME.okay` with `NAME.out` (the
   exact standard output; `NAME.code` for a non-zero exit code; `NAME.flags` for build options such as
   `--release`). A new refusal gets `bad/NAME.okay` with `bad/NAME.err` holding the exact first line, path included
   (`bad/NAME.okay:4:16: error OS2002: ...`). A panic gets `panic/NAME.okay` with `panic/NAME.err` (the whole panic
   text) and `.out` if it printed first. A program of several files is a folder `NAME/` with `main.okay`.
3. **New error codes** take the next free number: `grep -o '"OS2[0-9]*"' okayscript/native/src/*.cpp | sort -u |
   tail -1` (OS2101 was the highest on 2026-12-05; OS1001 to OS1003 are the lexer and parser). Messages say what is
   wrong and what to write instead, in plain words.
4. **Run everything:** `bash okayscript/native/build.sh --test` (all three targets, interop, selfhost, thread stress,
   okay.math, the language server, the benchmark check). On 2026-12-04 it passed 203 run, 45 panic and 281 bad programs (after #1552)
   per target. `SAN=1` runs it under AddressSanitizer and UBSan. A change to `tools/okaycodegen/` also runs
   `bash tools/okaycodegen/build.sh --test` and okay-cc's tests.
5. **Speed (rule 2b).** A change to the compiler, OkayCodegen or `okayscript/okay` must keep
   `python3 okayscript/native/tests/bench/bench_check.py` passing (no benchmark more than 2% above its baseline);
   `--update-baseline` only in a change that says why.
6. **Our own code (rule 19a).** Write from specifications, manuals and papers; never from GCC, LLVM, Rust, Go or any
   other project's code; do not run other projects' programs to compare outputs. Name what each new part was written
   from, and any possible IP conflict, in the design note's report section and the PR.
7. **Record it.** Add or update a numbered report section in `docs/scripting/okayscript_systems_design.md` (what,
   tests as run, speed, security, not done, written from), the OkayScript line of `STATUS.md`, and the wiki pages
   (next section).
8. **Before pushing:** `bash scripts/precheck.sh --build <dir> --tests` (rule 6/7a); it runs the benchmark check when
   `okayscript/native/`, `okayscript/okay/` or `tools/okaycodegen/` changed.
9. **Windows build rule (21a):** the compiler is also cross-compiled with MinGW's win32 thread model
   (`build.sh --windows`): no `<thread>`, `<mutex>` or `std::condition_variable` in its sources.

## Keeping the wiki true

**Permanent rule:** every change to the OkayScript language, the native compiler, its command line, the standard
library or the script VM updates the affected pages in `docs/wiki/okayscript/` **in the same change**, and keeps
`python3 scripts/wiki_examples.py` passing. The GitHub Wiki is a copy of that folder, published by
`.github/workflows/wiki-sync.yml` only when every example passes; never edit the wiki on GitHub.

How the checker works (`scripts/wiki_examples.py`): every fenced block whose language is `okayscript` must name its
mode in the info string:

| Info string | Checked as |
|---|---|
| `okayscript run` | built and run; standard output must equal the `output` block right after it (an empty block for no output); `exit=N` for a non-zero exit code; `flags=--release` (comma-separated) for build options |
| `okayscript check` | must compile; `target=windows-x64` or `target=linux-arm64` for another target |
| `okayscript error=OS2049` | must be refused, with that code in the first error line |
| `okayscript panic` | built and run; must exit 70; an `output` block after it is compared with standard output |
| `okayscript vm` | run by the script VM; compared with the `output` block |
| `okayscript file=geo.okay` | not compiled alone: saved beside the next checked block of the page, which imports it |

Grammar, pseudo-code and planned syntax go in `text` blocks; C++ in `cpp` blocks. Show an error's real message in a
`text` block next to an `error=` block, copied from a real run (the checker compares only the code). Never put code for
a planned feature in an `okayscript` block.

```text
python3 scripts/wiki_examples.py                     # every page
python3 scripts/wiki_examples.py --page AI-Developer-Guide -v
python3 scripts/wiki_examples.py --list              # list the examples and their modes
OKAYSCRIPT=/path/to/okayscript python3 scripts/wiki_examples.py
```

Page conventions: a one-paragraph summary and a contents list at the top; a status line (**Implemented**,
**Experimental**, **Incomplete**, **Planned**, with targets) at the top of each feature section; links between pages as
`[Memory Management](Memory-Management)`; repository paths in backticks, never github.com links (CLAUDE.md rule 19b);
a "Sources" section at the end naming the files the page was written from; no pictures (rule 4b). When a feature
changes state (for example a Planned item lands), update [Language Development Roadmap](Language-Development-Roadmap)
and every page that mentions it (`grep -rn 'Planned' docs/wiki/okayscript/`).

## Checklist before you report done

- [ ] `okayscript check` passes for every target the code is meant for.
- [ ] `okayscript run` output was seen, with and without `--release` (and `--no-opt` for compiler changes).
- [ ] Allocating programs end with `LiveBlocks()` at 0.
- [ ] Compiler or library change: a test that failed before the change; `build.sh --test` passes; `bench_check.py` passes.
- [ ] Wiki pages updated; `python3 scripts/wiki_examples.py` prints "N of N examples give what the pages say".
- [ ] Report says exactly what was run and what was not (unverified on Windows or ARM64 hardware unless
      `okaycodegen-run` ran it).

## Sources

- Grammar: `okayscript/native/src/ModuleParser.cpp`; the design's sketch in `docs/scripting/okayscript_systems_design.md`
  section 1.4 (which also lists planned forms; `defer` (round E8) and attributes (round E3) are in the parser now).
- Rules and messages: `okayscript/native/src/Check.cpp`; the tests `okayscript/native/tests/bad/*.err`.
- Behaviour: `okayscript/native/tests/run/*.okay` and `.out`.
- Test layout: `okayscript/native/tests/run_tests.sh` (header comment).
- Wiki checker: `scripts/wiki_examples.py` (header comment); publishing `.github/workflows/wiki-sync.yml`.
- Project rules: `CLAUDE.md` (rules 2b, 6, 7a, 19a, 19c, 19d, 21a).
