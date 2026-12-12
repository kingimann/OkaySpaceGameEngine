# Language Reference

This page is the complete rule book of the OkayScript files the native compiler builds: program files and module
files. It lists every
keyword, every operator with its precedence, every literal form, every statement and declaration, the module and import
rules, visibility, comments, and what the compiler refuses. Each rule names the error code the compiler gives when it
is broken (the codes are explained on [Common Errors and Solutions](Common-Errors-and-Solutions)). Other pages explain
each area in more depth; this page is the place to look a rule up.

Contents

- [Files](#files)
- [Program files](#program-files)
- [Comments](#comments)
- [Statements and line breaks](#statements-and-line-breaks)
- [Names](#names)
- [Keywords](#keywords)
- [Literals](#literals)
- [Types](#types)
- [Operators and precedence](#operators-and-precedence)
- [Conversions with as](#conversions-with-as)
- [Statements](#statements)
- [Declarations](#declarations)
- [Generics and constraints](#generics-and-constraints)
- [Modules and imports](#modules-and-imports)
- [Visibility](#visibility)
- [The main function](#the-main-function)
- [Built-in functions](#built-in-functions)
- [unsafe](#unsafe)
- [Attributes](#attributes)
- [What the compiler refuses](#what-the-compiler-refuses)

## Files

Status: **Implemented** (linux-x64, linux-arm64, windows-x64).

A source file is UTF-8 text. There are two kinds (design note 65):

- A **program file** has no `module` line. It is the file given to `okayscript build`, `run` or `check`, and its
  top-level statements are the program ([Program files](#program-files)).
- A **module file** starts with `module` followed by a name on the same line. It holds declarations only and is meant
  to be imported; a statement at its top level is OS2111. The file given to `build`, `run` or `check` may also be a
  module file with a `function main()` (the form every program had before 2026-12-05).

A file that is imported must be a module file: an imported file without a `module` line is OS1003. The order inside
a file is fixed:

```text
module name                    // module files only: exactly once, first (comments may come before it)
import a.b [as alias]          // zero or more, all before anything else (a later `import` is OS1002)
item ...                       // functions, structs, classes, enums, interfaces, constants, module variables
statement ...                  // program files only: mixed with the items, run in written order
```

Items can be written in any order: a function may call one written further down, and a type may be used before it is
declared. There are no nested functions and no items inside function bodies (a function inside a function is
OS1002).

## Program files

Status: **Implemented** (linux-x64, linux-arm64, windows-x64; design note 65).

A program file needs no `main` and no `module`. The owner's two examples are whole programs:

```okayscript run
print("Hello World")
```

```output
Hello World
```

```okayscript run
function Add(int a, int b) -> int {
    return a + b
}
int result = Add(10, 20)
print(result)
```

```output
30
```

The rules:

- **Order.** The top-level statements run once, in the order they are written, as the body of the program's `main`,
  which the compiler makes from them. Declarations may stand before, between or after them.
- **Declarations or statements.** A line that starts with `function`, `struct`, `class`, `shareable class`, `enum`,
  `interface`, `extend`, `const`, `public`, `unsafe` (before a function), `threadlocal`, or `extern "C"` / `export "C"`
  is a declaration and belongs to the file, as in a module file. Anything else is a statement. A declaration in the
  old form (`int Add(int a) { .. }`) is OS2101, never read as a call.
- **Top-level variables are locals of the program's `main`**: any type works (`string`, `List<T>`, class objects),
  they are cleaned up like any local, and they are kept in registers. A function cannot use them: OS2112 (`pass it as
  a parameter, or make it a const`). A lambda written in the top-level code captures them by the usual rules. A
  top-level `const` and a `threadlocal` variable are declarations: functions can use them. A program that needs a
  variable its functions share keeps the module form (`module name`, the module variable, `function main()`).
- **`when` at the top level**: its declarations belong to the file; its statements run where the `when` is written,
  as one block (their names end with it).
- **End and exit code.** At the end of the statements, at a top-level `return`, or when an error leaves the code, the
  top-level variables are cleaned up in the reverse order of their declarations, then the program ends. `return n`
  (an `int`) gives the exit code n; `return` alone or the end of the file gives 0. A `return` with another type is
  OS2014. A panic ends the program with exit code 70 at once, as anywhere.
- **Errors.** `throw` and `try` work at the top level. The first error type that leaves the top-level code is the
  program's (a second one is OS2092 `the top-level code throws E`); such an error is written on standard error
  (``error: `main` ended with the error E.Case``, then where) and the exit code is 1, as for a `main` that throws.
- **One start.** A program file has top-level statements or an explicit `function main()`, not both (OS2110). With
  neither it has nothing to run (OS2014).
- **Imports.** An imported file is a module file and holds declarations only, so importing it never runs a statement.
- **Objects for C and C++** (`--emit obj`): the host program's `main` runs, so top-level statements are refused
  (OS2113).
- **Names.** The program's functions are named after the file (`add.okay`: `add.Add` in traces and the `--map`), or
  `program` when the file name is not a plain identifier or is a word of the language. The made `main` is the symbol
  `main`; a panic in the top-level code is traced `at main (file:line:col)` at the statement.
- **Cost.** None: the program compiles to exactly the machine code of the same statements written inside
  `function main()` (the compiler's tests compare the IR and the code, `okayscript/native/tests/zero_cost/`).
- **The VM reads the same text differently.** `okayscript script file.okay` (and the bare `okayscript file.okay`) runs a
  file on the script VM, where numbers are floats and top-level variables are globals; see
  [Compiler Commands and Options](Compiler-Commands-and-Options#one-program-two-ways-to-run).

Declarations after the statements that use them, a top-level `return`, and cleanup at the end:

```okayscript run exit=2
class Door {
    string name  // its own copy: a class object cannot keep a view of its caller's text (the view rule)
    public constructor(string_view n) {
        name = string(n)
    }
    destructor() {
        print("closing")
        print(name)
    }
}

Door front = Door("front")
Door back = Door("back")
print(Area(Size { w = 3, h = 4 }))
if (Area(Size { w = 1, h = 1 }) == 1) {
    return 2
}
print("not reached")

struct Size {
    public int w
    public int h
}

function Area(Size s) -> int {
    return s.w * s.h
}
```

```output
12
closing
back
closing
front
```

## Comments

Status: **Implemented**.

| Form | Meaning |
|---|---|
| `// text` | comment to the end of the line |
| `# text` | also a comment to the end of the line |
| `/* text */` | block comment; may span lines; does **not** nest (the first `*/` ends it) |

```okayscript run
module comments
// a line comment
# another line comment
/* a block
   comment */
function main() {
    print(1) // after code
    print(2) # also after code
}
```

```output
1
2
```

There are no documentation comments with a special meaning; tools read plain comments.

## Statements and line breaks

Status: **Implemented**.

- A statement ends at the end of its line or at a `;`. Semicolons are optional. Two semicolons in a row (`;;`) are
  OS1002.
- An expression goes on over a line break when the break is inside `( )`, `[ ]` or `{ }` (of a struct literal), or
  when the next line starts with a binary operator **other than** `*`.
- A line that starts with `*`, `(`, `[`, `++` or `--` always starts a new statement (so `*p = 1` on its own line is a
  store through a pointer, not a multiplication).
- `if (c) a() else b()` may be written on one line: `else` ends the statement before it.

```okayscript run
function Add(int a, int b) -> int { return a + b; }

int x = 1; int y = 2; print(Add(x, y)); x = x
   + 10
   print(x)
   print(Add(
       3,
       4))
```

```output
3
11
7
```

## Names

Status: **Implemented**.

- A name starts with a letter or `_` and goes on with letters, digits and `_` (ASCII only). Names are case-sensitive.
- `a.b.c` is read as a name and fields: a module alias, then a member (`geo.Point`), or a value and its fields
  (`p.pos.x`).
- A local name cannot be declared twice in one function, also not in an inner block (`int x` inside a block that
  already sees an `x` is OS2004: there is no shadowing). A local cannot reuse the name of a module constant or
  variable (OS2004), and a method's local cannot reuse a field name (OS2004).
- The names in the [keyword](#keywords) table that the lexer reserves cannot be used as names. The other keywords
  are only special where they are expected, and can be used as names (`int match = 1` compiles), but that is
  confusing and best avoided.
- Usual style in the standard library and the tests: `PascalCase` for types, functions and methods (`List`, `Push`),
  `camelCase` for locals and fields, `UPPER_CASE` for constants. The compiler does not enforce a style.

## Keywords

Status: **Implemented** unless the row says **Planned**.

Reserved by the lexer (never names): `var if else while for in function return true false break continue`. Using one
where a name is expected (`function F(int in)`) is OS1002, and the message says the word is reserved; `in` stays
reserved by design, for `foreach (x in xs)` (design note 101).

Words with a meaning in module files:

| Word | Use |
|---|---|
| `module` | first line: the module's name |
| `import`, `as` | `import a.b as c`; `as` also converts (`x as long`) |
| `public`, `internal`, `private` | who may use a declaration ([Visibility](#visibility), design note 75): `public` everyone, `internal` the module, `private` (the default) a member's own type or a top-level name's module; not reserved (`private` and `internal` only before a declaration) |
| `protected` | refused (OS2191): OkayScript types do not inherit |
| `get`, `set`, `value` | a property's accessors and the new value in `set` ([Properties](Structures-and-Objects#properties-get-and-set)); not reserved |
| `void` | a function that returns nothing |
| `bool`, `char`, `short`, `int`, `long`, `float`, `double`, `signed`, `unsigned` | built-in type names (C++ spelling, fixed sizes: [Types](#types)); `signed` and `unsigned` only start a two-word name (`signed char`, `unsigned int`, ...) |
| `string_view`, `string` | the text view type and the standard text type ([Types](#types)) |
| `var` | a local or module variable whose type comes from its value |
| `const` | a constant (module level or local) |
| `struct`, `class`, `shareable` | value types; reference-counted classes; `shareable class` for threads |
| `enum`, `interface` | enums (plain or with data); interfaces |
| `this` | the value a method is called on (`this`, `ref this`, `own this` as the first parameter) |
| `ref`, `own` | parameter modes, and the same words at the call (`ref x`, `own x`); `function F(..) -> ref T` a `ref` result |
| `weak` | a field that does not keep a class object alive |
| `unsafe` | an `unsafe` block or function: pointers and raw system calls |
| `ptr` | `ptr<T>`, a raw pointer type |
| `if`, `else`, `while`, `for`, `do`, `foreach`, `in`, `break`, `continue`, `return` | control flow (`do` is the [do-while loop](Functions-and-Control-Flow#do-while)) |
| `switch`, `case`, `default` | `switch` on integers, chars and plain enums |
| `match` | pattern matching on enums, numbers, chars, bools and `string_view`s; also a value (`x = match (v) { .. }`, round E1) |
| `is` | `x is T`, `if (x is T name)` on interface values; `x is Has(v)`, `x is None`, `t is Token.Number(n)` on enum values (round E1) |
| `throws`, `throw`, `try`, `catch` | typed errors; `throw` also as a branch's value, `catch return` / `catch continue` / `catch break` (round E1) |
| `with` | `v with { f = x }`: a changed copy of a struct value (round E1); not reserved (only after a value, before `{`) |
| `repeat`, `until` | `repeat N { }` and `repeat { } until (c)` loops (design note 112, [details](Functions-and-Control-Flow#repeat)); not reserved (`repeat` only at the start of a statement before `{` or a count, `until` only after the block) |
| `from` | `Case(from E e)` in an error enum: the case a `try` call's error `E` becomes (round E1); not reserved |
| `None` | alone where a `T?` is wanted: the empty optional (round E1); a name otherwise |
| `spawn` | `spawn F(args)` runs F on a new thread |
| `threadlocal` | a module variable with one copy per thread |
| `extern`, `export` | `extern "C"`, `export "C"`: C interop |
| `extend` | `extend T : I { methods }`: [adds methods and interfaces](Structures-and-Objects#extend-adding-methods-and-interfaces-to-a-type) to a struct or class declared elsewhere |
| `when` | `when os == linux { .. }`: a [choice made while compiling](Functions-and-Control-Flow#when-choices-made-while-compiling); not reserved (only at the start of an item or statement). `when foreach (f in meta.Fields<T>()) { .. }`: a loop unrolled while compiling, one copy per field or case ([okay.meta](Standard-Library-Reference#okaymeta), round E3) |
| `attribute`, `@` | `attribute name` declares an attribute; `@name`, `@name(args)` before a declaration ([Attributes](#attributes), round E3); `attribute` is not reserved (only before a name at the top level) |
| `true`, `false` | the two `bool` values |
| `function` | starts every named function and method: `function Name(params) -> R { .. }` (since 2026-12-05; the old form `R Name(..)` is OS2101) |
| `->` | before a function's result type (`-> long`, `-> ref T`); function types and lambdas keep `=>` |
| `constructor`, `destructor` | `constructor(params) { .. }` and `destructor() { .. }` in a struct or class (since 2026-12-05; the methods `Init` and `Cleanup` are OS2101). Not reserved: only at the start of a member, before `(` |
| `defer` | `defer statement`: runs the statement when its block is left ([below](#statements), round E8); not reserved (only at the start of a statement, before a name, `{` or `if` on the same line) |
| `async`, `await` | `async function F()` runs as a task on okay.async's worker threads; `await t` waits for one ([async and await](Multithreading-and-Async#async-and-await), design note 73) |
| `event`, `emit` | `event Died(int hp)` declares an event; `emit x.Died(5)` calls its handlers in order ([Events](Structures-and-Objects#events-event-emit-subscribe-and-unsubscribe)); not reserved (only before a name and `(`) |
| `dynamic` | the type of a [value whose kind is known while running](Data-Types-and-Variables#dynamic-values-whose-kind-is-known-while-running) (okay.dynamic) |

There is no `null`, `new`, `delete`, `goto`, `static`, `private`, `protected`, `virtual`, `override`, `namespace`,
`using`, `typedef` or `sizeof` (a type gets another name with
[`type Name = Existing`](Data-Types-and-Variables#type-aliases)). Using one is an unknown name (OS2001) or a syntax error (OS1002).

## Literals

Status: **Implemented**.

### Whole numbers

| Form | Example | Notes |
|---|---|---|
| decimal | `42`, `0`, `9223372036854775807` | |
| hexadecimal | `0xFF`, `0X1f` | digits `0-9a-fA-F`; at most 64 bits (OS1001 otherwise) |
| binary | `0b1010` | digits `0` and `1` |

- There are no digit separators (`1_000` is OS1001: `'1_000' is not a number`), no octal form, and no suffixes (`5L`,
  `2u`, `1.0f` are OS2011: "a number suffix is not in the language").
- A malformed number is refused where it is written (OS1001): two points (`1.2.3`), a letter glued on (`12abc`), a digit
  that is not of the base (`0x12G4`, `0b102`), a hex or binary number past 64 bits, a value too large for a double
  (`1e999`). Compiled programs and game scripts read numbers, escapes and character literals with the same code (one
  lexer, since 2026-12-08), so they take the same values and give the same errors; `okayscript script` gives the value
  the same type too, while game scripts in the engine keep it as a 32-bit float
  ([Scripts and Programs](Scripts-and-Programs#the-same-text-the-same-numbers)).
- A whole-number literal has no fixed type. It takes the type it is used as: the declared type of the variable, the
  parameter's type, or the other operand's type (`unsigned char a ...; a + 1000` makes `1000` an `unsigned char`, which does not fit:
  OS2003). When nothing decides, it is `int` (`var a = 5` is an `int`; `var a = 3000000000` is OS2003).
- The value must fit the type it takes, or it is OS2003 (`256 does not fit in unsigned char`).
- `-5` is unary minus applied to `5`; `-9223372036854775808` is accepted as a `long`.

### Floating-point numbers

`1.5`, `0.25`, `.5`, `2e10`, `1.5e-7`, `3E+2`. A literal with `.` or an exponent is a float. It takes `double` unless the
place it goes to is `float`. A `float` literal that does not fit is OS2003 (`3.5e38 does not fit in float`).
A number with more than one `.` (`1.2.3`) is OS1001 (since 2026-12-08, design note 112; it was read as `1.2`).
A float literal beside a whole-number variable is the same mix as two variables (`long a; 7.5 + a` is OS2012, "`+`
mixes long and double: convert one side with `as`"), and beside a whole-number literal it makes the operation a double
one, so `%`, `&`, `|`, `^` refuse it (`7.5 % 2` is OS2012, "`%` needs integers, found double", as `7.5 % 2.0` is);
before 2026-12-08 both ran the operation on the float's bits as a whole number (design note 112).

### Booleans

`true` and `false`, of type `bool`.

### Characters

`'a'`, `'é'`, `'😀'`, `'\n'`, `'\u{1F600}'`. A character literal holds exactly one Unicode scalar value (type `char`,
32 bits). An empty literal, two characters, a surrogate (`'\u{D800}'`) or a value above `U+10FFFF` is OS1001.
Where an `unsigned char` is wanted (beside one in `==` or `-`, a `case`, a pattern, an argument), an ASCII literal (below
128) is that byte: `c == '/'`, `b - '0'` (round E1, native compiler); a non-ASCII one there is OS2002.

### Strings

| Form | Example | Escapes |
|---|---|---|
| normal | `"line\n"` | yes (table below); may also contain real line breaks |
| triple-quoted | `"""` text over several lines `"""` | none: the text is taken as written; a line break right after the opening `"""` is dropped |
| verbatim | `@"C:\path"` | none; `""` stands for one `"` |

Escapes in normal strings and character literals:

| Escape | Character |
|---|---|
| `\n`, `\t`, `\r` | line feed, tab, carriage return |
| `\0` | the zero byte |
| `\\`, `\"`, `\'` | backslash, double quote, single quote |
| `\u{X...}` | the Unicode character with that hexadecimal number (1 to 8 hex digits) |
| `\xHH` | the byte with that hexadecimal value (exactly two hex digits; design note 112) |

Any other escape is OS1001 (`unknown escape \`\q\` in a character literal`).

`\xHH` (since 2026-12-08; the native compiler and `okayscript script` read it with the same code) puts one byte in the
text. `\x00` to `\x7F` are the ASCII characters (the
same as `\u{0}` to `\u{7F}`). `\x80` to `\xFF` are single bytes, not characters: `"\xFF"` is one byte long, while
`"\u{FF}"` is `ÿ`, two bytes of UTF-8. So a string with them is valid UTF-8 only when its bytes make whole UTF-8
sequences (`"caf\xC3\xA9"` is `"café"`); the compiler does not check that, and `.length` counts bytes. This is for
binary data written as text, such as a file signature (`"\x89PNG\r\n\x1a\n"`). In a character literal only `\x00` to
`\x7F` are allowed (a `char` holds a Unicode character, so `'\xE9'` is OS1001, which says to write `'\u{E9}'`). Fewer
than two hex digits (`"\x4"`) is OS1001. A string literal has type `string_view`.
A `string` is read as its `string_view` wherever a `string_view` is wanted (round E5, X28), under the view rule
([Memory Management](Memory-Management#views-of-strings)).

```okayscript run
module literals

function main() {
    print(0xFF)
    print(0b1010)
    print(1e3)
    print(2.5e-3)
    print('x')
    print("tab\there \"quoted\" \u{41}")
    print("\x48\x69 caf\xC3\xA9")
    print(@"no\escapes")
    print("""two
lines""")
}
```

```output
255
10
1000.0
0.0025
x
tab	here "quoted" A
Hi café
no\escapes
two
lines
```

### Interpolated strings

**Status: Implemented** (round E5, X7, 2026-12-05; native compiler, all three targets; the script VM reads `$"..."`
with its own `format`). `$"text {value} text"` is a new `string` made of the text and the values of its holes, in
order. `$"""..."""` is the same over several lines, with no escapes. A hole holds one expression of any type with a text
form: whole numbers, `float`, `double`, `bool` (`true`/`false`), `char`, `string_view`, `string`, enums (`Rock`,
`Hit(3)`), arrays and `List` (`[1, 2]`), and structs that list `Text` ([Structures and
Objects](Structures-and-Objects)); anything else is OS2150. `{{` and `}}` write one brace.

A hole may end with format marks after a `:`, our own short set, in this order (owner default 10):

| Mark | Meaning | Example | Gives |
|---|---|---|---|
| `x`, `X` | hex digits of a whole number (its bits at its own width), lower or upper case; a width after it is the digit count, filled with zeros | `{255:x}`, `{-1 as int:x}`, `{42:X8}` | `ff`, `ffffffff`, `0000002A` |
| `+` | a `+` before positive numbers too | `{5:+}` | `+5` |
| `0` | fill the width with zeros, after the sign (numbers) | `{-5:06}` | `-00005` |
| a width | at least this many characters, spaces on the left (any value) | `{"ab":5}` | `   ab` |
| `.N` | exactly N digits after the point (`float`, `double`; at most 30), rounded from the exact binary value with ties to the even digit, as C's `printf("%.Nf")` | `{2.675:.2}`, `{0.5:.0}` | `2.67`, `0` |

A mark that does not fit the value (`x` on a double, `.2` on a long, `+` on text) is OS2152; one that is not in the
set is OS2151. `okayscript script` writes these marks the same way since 2026-12-12 (design note 220), and stops
with OS2152 when the hole is written; a spec outside the set there is its older `format` spec.

**What it compiles to.** `s.Append($"...")`, written as a statement on a string `s` in a variable or a field, appends
each piece straight into `s`: the same calls as writing them by hand (a literal piece is `Append` of the text, one byte
is `PushByte`, a number `AppendI64`/`AppendU64`, a `double` `AppendF64` ...), and the same machine code, checked by the
test `tests/same_code/interp_append`. Anywhere else, `$"..."` makes one new `string` and appends into it. Pieces are
appended in order, so a hole sees what the pieces before it wrote.

```okayscript run
long hp = -7
string name = string("ship")
double t = 2.675
print($"{name}: hp={hp} alive={hp > 0} hex={255:x} t={t:.2} [{hp:5}] [{hp:+04}] {{braces}}")
string line = string()
for (int i = 0; i < 3; i++) {
    line.Append($"{i}:{i * i} ")
}
print(line)
print($"""two
lines {hp}""")
```

```output
ship: hp=-7 alive=false hex=ff t=2.67 [   -7] [-007] {braces}
0:0 1:1 2:4 
two
lines -7
```

## Types

Status: **Implemented**. [Data Types and Variables](Data-Types-and-Variables) explains each one.

| Type | Written | Size |
|---|---|---|
| signed integers | `signed char`, `short`, `int`, `long` | 1, 2, 4, 8 bytes |
| unsigned integers | `unsigned char`, `unsigned short`, `unsigned int`, `unsigned long` | 1, 2, 4, 8 bytes |
| sizes and indexes | `unsigned long` (lengths), `long` | 8 bytes (every target is 64-bit) |
| floats | `float`, `double` | 4, 8 bytes (IEEE 754 binary32, binary64) |
| `bool` | `true`/`false` | 1 byte |
| `char` | one Unicode scalar value (U+0000 to U+10FFFF, no surrogates), unsigned | 4 bytes |
| `string_view` | a borrowed UTF-8 text view (pointer and length) | 16 bytes |
| fixed array | `T[N]`, `T[N][M]` | N elements, stored inline |
| slice | `T[]` | a view: pointer and length, 16 bytes |
| raw pointer | `ptr<T>` | 8 bytes |
| optional | `T?` (the same as `Optional<T>`) | |
| function value | `(T, U) => R`, `() => void` | 16 bytes |
| tuple | `(T, U)`, `(T, U, V)`, `(T, U, V, W)` ([below](#tuples)) | its items, as a struct |
| C function pointer | `extern "C" (T, U) => R` | 8 bytes |
| user types | `struct`, `class`, `enum`, `interface`, and generic ones `Name<T>` | |
| standard library | `string`, `List<T>`, `Map<K, V>`, `Box<T>`, `Optional<T>` | always available |

The sizes are guaranteed and the same on every target (linux-x64, linux-arm64, windows-x64); unlike C++, `long` is
64-bit on Windows too. A two-word name (`unsigned long`, `signed char`, ...) is one type everywhere a type can be
written: `List<unsigned char>`, `unsigned int[4]`, `ptr<unsigned char>`, `x as unsigned long`, `(unsigned char)x`,
`SizeOf<unsigned short>()`, in `extern "C"` signatures and function types. `signed char` and `unsigned char` are
integers (they print as numbers); text is UTF-8 and one character is a `char`.

OkayScript has exactly these names (since 2026-12-04, before which the types were written `i8` ... `i64`, `u8` ...
`u64`, `isize`, `usize`, `f32`, `f64`, `str` and `String`). Refused with **OS2100**, naming what to write:

| Written | Refused because | Write |
|---|---|---|
| `i32`, `u8`, `f64`, `str`, `String`, `usize`, ... | the names before 2026-12-04 | the new name the message gives (`int`, `unsigned char`, `double`, `string_view`, `string`, `unsigned long`) |
| `byte`, `sbyte`, `ushort`, `uint`, `ulong` | old alias words | `unsigned char`, `signed char`, `unsigned short`, `unsigned int`, `unsigned long` |
| `signed` or `unsigned` alone | not a full name | `signed char`, `short`, `int`, `long`, or `unsigned int` (...) |
| `long long`, `long int`, `signed long`, `unsigned long long` | C++ spellings of the 64-bit type | `long` or `unsigned long` |
| `short int`, `signed int`, `unsigned short int` | C++ spellings with an extra word | `short`, `int`, `unsigned short` |
| `long double` | no wider float | `double` |

A type word cannot be the name of a variable declared right after another type word: `long signed = 1` is read as
the type `long signed` and refused (OS2001 "unknown name \`long signed\`"). Pick another name.

`void` is not a type of value (OS2002), except in `ptr<void>`, a pointer to memory of no known type
([Memory Management](Memory-Management#unsafe-and-raw-pointers), design note 116). `dynamic` is **Implemented** (okay.dynamic, [Data Types](Data-Types-and-Variables#dynamic-values-whose-kind-is-known-while-running)).

## Operators and precedence

Status: **Implemented**.

From the tightest binding (1) to the loosest (13). Operators on one row group left to right (`a - b - c` is
`(a - b) - c`).

| Level | Operators | Meaning |
|---|---|---|
| 0 | `if (c) a else b` `match (v) { .. }` `throw E.Case` | a value chosen by a condition or a pattern; no value (round E1; the branches take whole expressions) |
| 1 | `f(x)` `a[i]` `a[lo..hi]` `a.b` `a?.b` `F(x) catch v` `F(x) catch return v` `v with { f = x }` | call, index, slice, field or method, the same only when `a` holds a value, call with a fallback value or a way out, changed copy |
| 2 | `-x` `!x` `~x` `*p` `&x` `(T)x` `try F(x)` `spawn F(x)` | negate, not, bitwise not, read through pointer, address of, C-style cast, pass an error on, start a thread |
| 3 | `x as T` `x is T` `x is Case(..)` | convert; test an interface value's struct; test an enum value against a pattern |
| 4 | `*` `/` `%` `*%` | multiply, divide, remainder, multiply wrapping |
| 5 | `+` `-` `+%` `-%` | add, subtract, and the same wrapping (two's complement, in every build) |
| 6 | `<<` `>>` | shift left, shift right |
| 7 | `<` `<=` `>` `>=` | compare |
| 8 | `==` `!=` | equal, not equal |
| 9 | `&` | bitwise and |
| 10 | `^` | bitwise exclusive or |
| 11 | `\|` | bitwise or |
| 12 | `&&` | logical and (the right side runs only if the left is true) |
| 13 | `\|\|` | logical or (the right side runs only if the left is false) |
| 14 | `??` | the value inside a `T?`, or the right side (run only for None); `a ?? b ?? c` is `a ?? (b ?? c)` |

`~x` (bitwise not, design note 82) turns every bit of a whole number around; the result has `x`'s type (`~0` is
4294967295 as an `unsigned int`, -1 as an `int`). It takes any integer type, and a type parameter with
`T: math.Integer`, and every integer SIMD vector (`~v` is `v.Not()`, every bit of every lane; design note 112); on a
float, `bool` (use `!`), `char` or a float vector it is OS2012. Constants with `~` are worked out while compiling.

Not operators in OkayScript (each is refused): the ternary `c ? a : b`, `??=`, chained assignment `a = b = c`, `++`/`--` inside an expression (`print(x++)`),
`**`, and `+` on strings. Note that `as` binds tighter than `*`: `a * 2 as long` is
`a * (2 as long)`.

Rules for the operands:

- **Arithmetic** `+ - * /` need two numbers of the same kind. Two integers of the same signedness widen to the wider
  type (`signed char + int` is `int`). Signed with unsigned, or an integer with a float, is OS2012 ("convert one side with
  `as`"). `%` and the bit operators need integers. `-x` needs a signed integer or a float. `float` widens to `double` by
  itself.
- **Comparisons** work on numbers of one kind, `char` with `char`, `bool` with `bool` (`==`, `!=`), `string_view` with `string_view`
  (`==`, `!=` only; `<` on `string_view` is OS2012), plain enums (`==`, `!=`), and pointers. A comparison gives `bool`;
  `a < b < c` is OS2012.
- **Logical** `&& || !` need `bool` (`if (n)` with an integer is OS2002).
- **Wrapping** `+% -% *%` (and `+%= -%= *%=`, round E1): the rules of `+` for whole numbers; a float or a struct is
  OS2012. They replace `math.WrappingAdd/Sub/Mul` (OS2109).
- **Shifts**: an `unsigned char` or `unsigned short` shifted left by a constant not below its width, where a wider
  unsigned type is wanted, is computed in that type (`unsigned int w = b << 24`, round E1); otherwise a constant shift
  past the width is OS2015.
- **Bit assignments** `<<= >>= &= |= ^=` (**Implemented** in the native compiler, design note 116, and in the script
  VM since 2026-12-10, design note 137, on a name, a field and a list item): `a <<= n` is `a = a << n` with the place `a` read once, and the same for the others. The place
  must be a whole number (a float is OS2012); `&= |= ^=` take a value of the place's type, the shifts a count of any
  integer type, with the checks of `<<` and `>>` (a constant count past the width is OS2015, a run-time one panics).
  The operator is written with nothing between its characters (`a & = b` is OS1002).
- **Bit functions** (**Implemented** in the native compiler, design note 116): what has no operator is in okay.math:
  `math.CountOnes(x)`, `math.LeadingZeros(x)`, `math.TrailingZeros(x)`, `math.RotateLeft(x, n)`,
  `math.RotateRight(x, n)`, `math.SwapBytes(x)`, for every integer type
  ([Standard Library Reference](Standard-Library-Reference#built-in-functions-compiler-intrinsics)).
- **Optionals** `??`, `?.` need a `T?` on the left (OS2002).
- **Structs** have operators only through methods with fixed names: `Plus` (`+`), `Minus` (`-`), `Times` (`*`),
  `Divide` (`/`), `Remainder` (`%`), `Negate` (unary `-`), `Equals` (`==`, `!=`), `Compare` (`<`, `<=`, `>`, `>=`; it
  returns a signed number), `Get`/`At` (`x[i]` to read / to change). See
  [Structures and Objects](Structures-and-Objects).
- **Integer division** truncates toward zero (`-7 / 2` is `-3`); the remainder has the sign of the left side
  (`-7 % 3` is `-1`). `>>` on a signed integer keeps the sign (`-16 >> 2` is `-4`); on an unsigned one it fills with
  zeros.
- **Checks at run time** (panic, exit code 70): division or remainder by zero; `MIN / -1`; a shift count equal to or
  larger than the width; in normal builds also `+ - *`, unary `-`, `++`, `--` and the compound assignments when the
  result does not fit (integer overflow). `--release` makes the overflow cases wrap (two's complement); the others
  always panic. Float operations never panic (`1.0 / 0.0` is `inf`).
- **At compile time**: a constant division by zero or shift past the width is OS2015.

```okayscript run
unsigned int flags = 1
flags <<= 4      // 16
flags |= 3       // 19
flags ^= 1       // 18
flags &= 0x1E    // 18
flags >>= 1      // 9
print(flags)
```

```output
9
```

```okayscript run
print(2 + 3 * 4)
print(10 - 2 - 3)
print(7 / 2)
print(-7 / 2)
print(-7 % 3)
print(1 << 4)
print(-16 >> 2)
unsigned int x = 0xF0
print(x & 0x3C)
print(x | 1)
print(x ^ 0xFF)
print(1 + 2 == 3 && 4 > 3)
print(0.1 + 0.2)
```

```output
14
5
3
-3
-1
16
-4
48
241
15
true
0.30000000000000004
```

## Conversions with as

Status: **Implemented**.

`x as T` converts explicitly; `(T)x` does the same for the primitive type words only (`(long)y`). Nothing converts by
itself except: an integer widening to a wider integer of the same signedness, and `float` widening to `double`.

| From | To | Rule |
|---|---|---|
| integer or `bool` | integer | keeps the low bits (two's complement): `300 as unsigned char` is `44`, `-1 as unsigned int` is `4294967295`; `true` is 1 |
| float | integer | truncates toward zero; out-of-range values saturate to the type's limit; NaN gives 0 |
| integer or float | float | nearest value |
| `unsigned int`, `unsigned char` | `char` | an `unsigned int` that is not a valid character panics (`invalid character value`); a constant is OS2003 |
| `char` | `unsigned int` | the code point |
| `char` | other integer, or other integer to `char` | OS2016: "go through unsigned int first" |
| plain enum | integer | the case's number |
| integer | enum | OS2016: "name one of its cases" |
| pointer | integer, integer to pointer, pointer to pointer | only inside `unsafe` (OS2009) |
| interface value | a struct `S` | gives `S?` (see [Structures and Objects](Structures-and-Objects)) |
| anything else | | OS2016 (`cannot convert int to bool with \`as\``) |

A literal converted with `as` takes the target type when it fits (`-1 as unsigned long`).

```okayscript run
int x = 300
print(x as unsigned char)
print(x as signed char)
print(-1 as unsigned int)
print(true as int)
double f = -3.7
print(f as int)
print(1e300 as int)
print(65 as char)
print('é' as unsigned int)
int y = 200
print((long)y * 3)
```

```output
44
44
4294967295
1
-3
2147483647
A
233
600
```

## Statements

Status: **Implemented** unless marked.

| Statement | Form | Notes |
|---|---|---|
| block | `{ ... }` | names declared inside end at the `}` |
| variable | `T name = value`, `T name`, `var name = value` | `T name` without a value must be set on every path before it is read (OS2007); `var` needs a value |
| local constant | `const name = value`, `const T name = value` | worked out while compiling (OS2020 if not); cannot be assigned (OS2022) |
| assignment | `place = value`, `place op= value` with `op` one of `+ - * / %` and the wrapping `+% -% *%` | the place: a variable, a field, an element, `*p`, a `ref` result |
| step | `place++`, `place--` | statements only, integers only |
| call | `F(args)` | an expression statement must do something: `x + 1` alone is OS2013 |
| `if` | `if (cond) stmt [else stmt]` | `cond` must be `bool`; braces optional |
| `while` | `while (cond) stmt` | |
| `for` | `for (init; cond; step) stmt` | each part may be left out; `for (;;)` loops forever; a variable declared in `init` lives in the loop only |
| range `for` | `for i in a..b stmt` | round E6 (the script VM too since 2026-12-10, design note 125): a to b - 1, b worked out once, `i` read only ([Ranges](Arrays-and-Collections#ranges)); a `{` after `b` starts the body, so `b` may be `lib.COUNT`; a struct literal there goes in parentheses (design note 82) |
| `foreach` | `foreach (x in e)`, `foreach (i, x in e)`, `foreach (k, v in map)`, `foreach (ref x in e)` | over arrays, slices, `string_view` (characters; `i` is the byte offset), `List`, `Map`, a range, a struct with `Next() -> T?`, and [queries](Arrays-and-Collections#queries); the names are read-only (OS2006) unless `ref` (round E6: changes the item in place); `var` may be written before a name |
| `ref` local | `ref var x = place`, `ref T x = place` | round E6: x is the place itself ([below](#ref-locals)) |
| tuple variables | `var (a, b) = tuple` | round E6: takes a tuple apart; `_` skips an item ([below](#tuples)) |
| `break`, `continue` | | `break` leaves the innermost loop or `switch`; `continue` the innermost loop (OS2024 elsewhere) |
| `return` | `return`, `return value` | a value in a `void` function, or none where one is needed, is OS2017; a function with a result that can reach its end is OS2008 |
| `switch` | `switch (v) { case 1, 2: ... default: ... }` | integers, chars, plain enums; **no fall-through**; values must be constants (OS2020), unique (OS2025); a case needs at least one statement (OS2026; write `{}` for none) |
| `match` | `match (v) { pattern [if guard] => stmt ... }` | enums, integers, chars, bools, `string_view`s; must cover every value (OS2050); every arm must be reachable (OS2051) |
| `throw` | `throw E.Case` | typed errors |
| `try`/`catch` block | `try { ... } catch (E name) { ... }` | typed errors |
| `unsafe` block | `unsafe { ... }` | pointers, raw system calls |
| `defer` | `defer stmt` | round E8: `stmt` runs at every way out of the block (its end, `return`, `break`, `continue`, an error), the latest `defer` first; only directly in a block (OS2183); it cannot leave its own code (OS2184), and what it uses cannot move before it runs (OS2185) or be a view or a name pointing into another variable (OS2186). A panic does not run it. Details: [Memory Management](Memory-Management#defer-code-that-runs-when-a-block-is-left) |
| `do`-`while` | `do stmt while (cond)` | the body runs once before the condition is first tested; `continue` goes to the condition; `do` without `while (cond)` after the body is OS1002 ([details](Functions-and-Control-Flow#do-while)) |
| `repeat` | `repeat N { ... }`, `repeat { ... } until (cond)` | design notes 112 and 125, the native compiler and the script VM: N (a whole number, worked out once) rounds, none for zero or less, the `for i in a..b` head rule for the `{`; the `until` form runs the block once before the condition is first tested and stops when it is `true`; `continue` goes to the condition ([details](Functions-and-Control-Flow#repeat)) |
| `when` | `when cond { ... } [else when cond { ... }] [else { ... }]` | a choice made while compiling from the build constants `os`, `arch`, `release`, `debug`, `panic_hook`, `object`, `freestanding`, `hosted` (a linux-x64 program that loads libraries); only the kept branch is checked; the kept branch is a block (OS2099 for an unknown constant or value; [details](Functions-and-Control-Flow#when-choices-made-while-compiling)) |
| `when` on a type | `when T == float { ... } [else when T != long { ... }] [else { ... }]`; also `T == List` (any List), `T == enum`, `T : math.Integer` (round E4) | in a generic: a choice made for each type it is made for (round E2, [below](#a-choice-by-type)); OS2123 outside a generic |

Patterns of `match`: `_` (anything), a name (takes the value), a literal (`1`, `-1`, `'a'`, `"text"`, `true`), a range
of whole numbers or chars (`'a'..='z'` with its high end, `0..10` without; round E1), or a case of an enum, with
patterns for its data (`Circle(r)`, `Shape.Rect(w, _)`). An arm ends at a line break, a `;` or a
`,`; its body is one statement or a block. Details and examples: [Functions and Control Flow](Functions-and-Control-Flow).

The forms added on 2026-12-03 (`do`-`while`, `when`, `extend`, an interface method with a default body) in one
program:

```okayscript run
interface Named {
    function Name(this) -> string_view {
        return "thing"                   // a default body
    }
}

struct Box {
    public long size
}

extend Box : Named {                     // Box gets the interface and one more method
    public function Twice(this) -> long {
        return size * 2
    }
}

when os == windows {
    const int kOsId = 2
} else {
    const int kOsId = 1
}

long n = 0
do {
    n += 3
} while (n < 10)
print(n)
Box b = Box { size = 4 }
print(b.Twice())
print(b.Name())
print(kOsId)
```

```output
12
8
thing
1
```

## Declarations

Status: **Implemented** unless marked.

```text
[public] function Name[<T, U: Iface>](params) [-> R] [throws E] { body }   function (no -> R: it returns nothing)
[public] function Name(params) -> ref R { body }                 function whose result is a place in a parameter
[public] unsafe function Name(params) [-> R] { body }            unsafe function: calls need an unsafe block
export "C" function name(params) [-> R] { body }                 callable from C
export "C" "prefix_" { name = Function, other = Type.Method }    one C function per entry, named prefix + name (round E8)
extern "C" function name(params[, ...]) [-> R]                   a C function defined elsewhere (no body)
extern "C" { function a(..) -> R  function b(..) }               several of them
[public] struct Name[<T>] [: Iface, Iface] { fields, constructor, destructor, methods and properties }
[public] [shareable] class Name[<T>] [: Iface] { fields, constructor, destructor, methods and properties }
[vis] constructor(params) { body }                               in a struct or class: what T(args) runs
destructor() { body }                                            in a struct or class: runs when the value ends
[vis] T Name { [vis] get { body } [vis] set { body } }           a property (`get => value` for a short get)
[public] enum Name[<T>] [: base] { Case, Case(T a, U b), Case = 5 }
[public] interface Name[<T>] [: Base] { function Method(this, T a) -> R ... }   a method with a body is a default
extend Type [: Iface, Iface] { methods }                        methods (and interfaces) added to a struct or class
when cond { items } [else when cond { items }] [else { items }] items kept only for some targets or build kinds
[public] const [T] NAME = value                                  constant, worked out while compiling
[public] const T[N] NAME = value, [public] const T[] NAME = [..]  constant array: data that is only read
[public] T name [= value]                                        module variable (zero when no value)
[public] var name = value                                        module variable, type from the value
[public] threadlocal T name [= value]                            one copy per thread
```

Parameters: `T name`, `ref T name`, `own T name`, `T name = default` (defaults only on the last parameters, never on
`ref`: OS2066). A method's first parameter may be `this`, `ref this` or `own this` (no word: it reads the value).
`[vis]` is `public`, `internal` or `private` (the default for a member). Calls: `F(a, b)`, and named arguments after
the positional ones: `F(a, height: 4, depth: 2)` ([Named arguments](Functions-and-Control-Flow#named-arguments)).
Fields: `[vis] [weak] T name [= starting value]`. Methods are functions written inside a struct, class or
interface, with `function` like any other. A constructor and a destructor take no `this` (they always change the value
being made or ended); a destructor takes no parameters; neither has a result type (OS2046). A method can have type
parameters of its own (`function Map2<U>(this, (T) => U f) -> Pair<U>`, round E6), except in an interface (OS2160).
There is no function overloading: two
functions with one name in one module is OS2004.

A module variable starts with a value known while compiling (OS2020 otherwise) and cannot hold a value that needs
cleanup, such as a `string` or a `List` (OS2060; a class reference written `T?` is allowed). Each declaration form is
shown with examples on the pages for [functions](Functions-and-Control-Flow), [types](Structures-and-Objects),
[threads](Multithreading-and-Async) and [C interop](Native-Library-Interoperability).

```okayscript run exit=3
module decls

const N = 4
const long BIG = 1 << 40
int counter
var start = 7
int[N] table

function main() -> int {
    counter += 2
    table[1] = start
    print(counter)
    print(table[1])
    print(BIG)
    const unsigned char small = 200
    print(small)
    return 3
}
```

```output
2
7
1099511627776
200
```

`const N = 4` without a type acts like a literal: it takes the type it is used as. With a type it has that type.

A **constant array** (design note 82, native compiler, every target) is written at module level as
`const T[N] NAME = value` or `const T[] NAME = [a, b, c]` (the length is the literal's). It is data in the program that
is only read: index it, read `.length`, walk it with `foreach`, copy it (`var t = NAME`). Changing an item, assigning
it, `ref` to an item, `&` of it, lending it as a slice (a slice can change its items) and `NAME[a..b]` are refused
(OS2022); copy it to do those. Details: [Data Types and Variables](Data-Types-and-Variables#constant-arrays).

## Generics and constraints

Status: **Implemented**. A generic function, struct, class, enum or interface takes type parameters (`<T>`, `<K, V>`);
each distinct list of type arguments makes one copy, checked and compiled like hand-written code, so a generic call
costs what the type's own function would ([Structures and Objects](Structures-and-Objects#generics)). A constraint
`T: I` (several: `T: I + J`) says what a type argument must have; a generic with constraints is checked once against
them, so inside it a `T` has only what they give (OS2124, OS2010), and a type argument that does not meet them is
OS2062. An interface's own type parameters may have constraints too (`interface Ranked<T: Ordered>`, 2026-12-10).

A **`const` type parameter** (2026-12-10, design notes 122 and 123) takes a value known while compiling instead of a
type: `struct Fixed<T, const unsigned long N> { public T[N] items }`, used as `Fixed<int, 4>` or `Fixed<T, N * 2>`.
Its type is a whole-number type, `bool` or `char`; the value is a literal, a constant or `+ - * / %` on them
(`(N + 1) * 2` may start with a bracket); inside the generic it reads as a typed constant (expressions, array sizes,
other type arguments, `when N == 4`); a call works it out from a `T[N]` or a `Fixed<T, N>` argument; a default
(`const int H = W`) fills a left-out last argument. Each value is its own copy. See
[Functions and Control Flow](Functions-and-Control-Flow#const-type-parameters) for the rules and errors.

### Built-in constraints

Round E2 (2026-12-05). Four interfaces that the built-in types meet without listing them:

| Constraint | Met by | What it gives a `T` inside the generic |
|---|---|---|
| `Ordered` (prelude okay.core) | every number type, `char`, `string_view`, `string`, and a struct that lists it with `function Compare(this, Self other) -> int` | `<` `<=` `>` `>=` `==` `!=` and `a.Compare(b)` (an `int` below 0, 0 or above 0) |
| `math.Number` (okay.math; it extends `Ordered`) | `signed char` ... `unsigned long`, `float`, `double` | also `+` `-` `*` `/`, unary `-`, `+=` and the like, whole-number literals (`T s = 0`), `as` to and from any number type and another `math.Number` parameter |
| `math.Integer` (extends `Number`) | the eight integer types | also `%` `&` `\|` `^` `<<` `>>` (any integer on the right), `++`, `--`, `+%` `-%` `*%` |
| `math.Floating` (extends `Number`) | `float`, `double` | also float literals (`x * 0.5`) |

Only the built-in number types are `math.Number`, `math.Integer` or `math.Floating`: a struct cannot list them
(OS2125). An interface whose methods take or give `Self` (as `Ordered` does) is a constraint only, never the type of
a value (OS2122). Each instance is checked again with its real type, so a step the type does not have is refused there,
naming the instance and where it was made (`-x` of an unsigned type, `Min` of two `string`s, OS2057). On `float` and
`double` a NaN is unordered: `<` is false both ways and `Compare` gives 0. Text is ordered by its bytes, which for UTF-8
is the order of the characters. The generic okay.math functions use these
([Standard Library Reference](Standard-Library-Reference#okaymath)).

### Self

In an interface, `Self` is the type that implements it; in the methods of a struct or class (and in a default body an
interface gives it), `Self` is that struct or class. Anywhere else it is OS2121. A struct's method matches an interface
method that takes `Self` when it takes the struct's own type there.

### A choice by type

Inside a generic function or a generic struct's methods, `when T == float { ... } else when T == double { ... } else
{ ... }` keeps the block of the first condition that holds for the type the copy is made for; the others are neither
checked nor compiled for it, so each block may do what only its own type can. A condition compares a type parameter
with a type (`==`, `!=`), joined with `&&`, `||`, `!` and brackets; the build constants `os`, `arch`, `release`,
`debug` may be mixed in. When the generic is checked against its constraints alone the blocks are not checked (each
copy checks its own). OS2123: `when T == float` where `T` is not a type parameter.

Since round E4 (2026-12-05) a condition can also ask (okay.json and okay.binary are written with these):

- `T == List`, `T == Map`, `T == Optional`: a generic type's name alone means any of its instances (`List<int>`,
  `List<string>` ...); the instance's own type argument comes through a call such as `WriteList(ref out, v)` with a
  parameter `List<E> v`.
- `T == enum`: T is a plain enum (cases with no values).
- `T : I`: T meets the interface or the constraint I: `T : math.Integer`, `T : math.Floating`, `T : Ordered`, or an
  interface a struct lists (`T : json.Fields`). `!(T : I)` is the opposite.

With `meta.Refuse("why")` ([okay.meta](Standard-Library-Reference#okaymeta)) in the last block, a generic says which
types it does not take, with its own message (OS2140).

```okayscript run
module constraints
import okay.math

function Total<T: math.Number>(T[] xs) -> T {
    T s = 0
    foreach (x in xs) {
        s += x
    }
    return s
}

function Largest<T: Ordered>(T a, T b) -> T {
    return if (a < b) b else a
}

function Kind<T: math.Number>(T x) -> string_view {
    when T == float || T == double {
        return "floating"
    } else when T == unsigned char || T == unsigned short || T == unsigned int || T == unsigned long {
        return "unsigned"
    } else {
        return "signed"
    }
}

struct Version : Ordered {
    public int major
    public int minor
    public function Compare(this, Self other) -> int {
        return if (major != other.major) major.Compare(other.major) else minor.Compare(other.minor)
    }
}

function main() {
    int[3] counts = [4, 5, 6]
    double[2] parts = [0.25, 0.5]
    print(Total(counts[..]))
    print(Total(parts[..]))
    print(Largest("pear", "plum"))
    print(Largest(Version(1, 9), Version(1, 10)).minor)
    print(Kind(2.5))
    print(Kind(3 as unsigned char))
    print(Kind(-3))
}
```

```output
15
0.75
plum
10
floating
unsigned
signed
```

```okayscript error=OS2124
module needs_number
function Half<T: Ordered>(T x) -> T {
    return x / 2
}
function main() {}
```

### Function type parameters and lambda copies

Round E6 (X12, design note 70). A type parameter can stand for a function: `F: (T) => R`. A lambda (or a named
function) given for it has its own type, and the generic gets a copy made for that lambda, in which the call is direct
(and the lambda is inlined). The same happens for a parameter written as a function type, `(T) => bool f`, of any
function: a lambda written in the call gets a copy of the function made for it. A function value held in a variable
is called through the value, as before. A lambda's parameter types may be left out where the generic's parameter says
them once its other arguments are known (`Fold(xs, 0 as long, (acc, x) => acc + x)`).

```okayscript run
function Twice<T, F: (T) => T>(T x, F f) -> T {
    return f(f(x))
}
function Count<T>(T[] items, (T) => bool keep) -> long {
    long n = 0
    foreach (x in items) {
        if (keep(x)) {
            n++
        }
    }
    return n
}
struct Pair<A> {
    public A left
    public A right
    public function Map2<U>(this, (A) => U f) -> Pair<U> {
        return Pair<U> { left = f(left), right = f(right) }
    }
}
long[4] a = [5, 1, 8, 3]
long limit = 4
print(Count(a, (x) => x > limit))
print(Twice(10 as long, (x) => x * 3))
var p = Pair<long> { left = 3, right = 4 }
print(p.Map2((x) => x > 3).right)
```

```output
2
90
true
```

### Tuples

Round E6 (X18, owner default 12). `(T, U)` is a value of two items (up to four) with no names: made by `(a, b)`, given
back by a function (`-> (long, long)`) and taken apart by `var (a, b) = value` (`_` skips an item; an item that owns
something, such as a `string`, names its place in the hidden tuple, which cleans it up). `==`, `<`, Hash and Copy come
from the items, `print` writes `(a, b)`, and a tuple can be a Map key. Its items cannot be read by name (OS2162): take it
apart, or use a struct, whose fields have names. `okayscript script` has them too since 2026-12-12 (design note 217): the
same values, unpacking, `==`, order, printing, Map keys and sorting, a tuple type's items converted and checked, and
the same refusals (OS2162, OS2002).

```okayscript run
function DivMod(long a, long b) -> (long, long) {
    return (a / b, a % b)
}
var (q, r) = DivMod(17, 5)
print(q)
print(r)
(int, bool) p = (3, true)
print(p)
print((1, 2) < (1, 3))
Map<(int, int), string_view> grid = Map<(int, int), string_view>()
grid.Set((1, 2), "rook")
print(grid[(1, 2)])
```

```output
3
2
(3, true)
true
rook
```

### ref locals

Round E6 (X21). `ref var x = place` (or `ref T x = place`, T the place's own type) names a place that exists: a
variable, a field or item of one, a slice's item, or a call with a `ref` result (`items.At(i)`, `items[i]`,
`map.At(key)`). Changing x changes the place. Like a `match` name, x points into its variable: after that variable is
changed, moved or lent with `ref`, x cannot be used (OS2059), so it never sees memory that moved. Only a change that
can reach x's place counts: after `ref var b = w.bodies.At(0)`, changing `w.steps` or pushing to another List of `w`
leaves b usable, while `w.bodies.Push(..)` or `w = ..` ends it. x can change the
place when the place can be changed (`At`, or `[ ]` on a List the function may change); otherwise it is read only
(OS2006). A new value or a field of a class object is OS2161. A place inside a place is fine
(`ref var b = s.actions.At(i).bindings.At(j)`, `grid.At(i).At(j)`; design note 101): x points into `s`, and a change
to `s` that can reach the path ends it. x ends with its block: once the block is left, its
variable can be changed or lent again freely, also inside a later loop (since 2026-12-07; before, a `ref` local from
an earlier loop made `for ... { Change(ref list) }` fail with OS2059, design note 95). A loop that changes or lends the
variable while x is still in scope is fine when the loop does not read x (design note 101); one that reads x is OS2059
(the next round would read it after the change).

```okayscript run
List<long> xs = List<long>()
xs.Push(4)
ref var first = xs.At(0)
first += 10
print(xs[0])
long[3] a = [1, 2, 3]
ref long second = a[1]
second *= 10
print(a[1])
```

```output
14
20
```

Two `ref`s to different parts of one value can be given to one call: different fields, and two items of one List,
which the call checks while the program runs (a panic when they are the same item).

```okayscript run
struct Body {
    public float v
}
struct World {
    public List<Body> bodies
    public int steps
}
function Apply(ref Body a, ref Body b, float j) {
    a.v -= j
    b.v += j
}
World w = World { bodies = List<Body>(), steps = 0 }
w.bodies.Push(Body { v = 1.0 })
w.bodies.Push(Body { v = 2.0 })
long i = 0
long k = 1
Apply(ref w.bodies[i as unsigned long], ref w.bodies[k as unsigned long], 0.5)
ref var first = w.bodies.At(0)
w.steps += 1
first.v += 10.0
print(w.bodies[0].v)
print(w.bodies[1].v)
```

```output
10.5
2.5
```

## Modules and imports

Status: **Implemented**.

- `import a.b` makes the module `a.b` usable under the name `b` (its last part); `import a.b as c` under the name
  `c`. Two imports under one name are OS2004. A module name is a dotted name, not a file path (`import "x.okay"` is
  OS2011).
- The module `a.b` is the file `a/b.okay`. It is looked for beside the importing file, then beside the main file,
  then in the standard library built into the compiler (`okay.x` is `okayscript/okay/x.okay`). Not found is OS2027.
- The imported file's `module` line must equal the name it is imported by (OS2029).
- Import cycles (`a` imports `b`, `b` imports `a`) are OS2028, reported with the chain.
- A file imported several times is read once. All files become one executable.
- Use: `alias.Name` for functions, types, struct literals (`geo.Point { x = 1 }`), constants, variables, enum cases,
  also in array sizes and `case` labels. There is no `import a.{x, y}` and no way to bring names in without the alias.
- `okay.core` (printing, `Optional`), `okay.mem` (`Box`), `okay.collections` (`List`, `Map`) and `okay.text` (`string`)
  are always loaded: `List`, `Map`, `Box`, `string` and `Optional` can be used without an import. Their other
  functions (for example `text.ParseI64`) need `import okay.text`.
- `okay.arch.linux_x64` is the raw system-call module (`import okay.arch.linux_x64 as sys`); it is only usable in
  `unsafe` code.

```okayscript file=shapes.okay
module shapes

public function Twice(int v) -> int {
    return v * 2
}
```

```okayscript run
module twonames
import shapes
import shapes as s

function main() {
    print(shapes.Twice(4))
    print(s.Twice(5))
}
```

```output
8
10
```

With a dotted name, `import util.text` reads `util/text.okay` and the module is used as `text.Twice(..)` (or under
the name given with `as`).

## Visibility

Status: **Implemented** (owner point 3, design note 75; checked while compiling).

- A top-level function, struct, class, enum, interface, constant or module variable is private to its module unless
  it is written `public` (`internal` and `private` may be written and mean the same as no word). Using a private name
  from another module is OS2030 (`\`Abs\` is private to module \`geo\`: add \`public\` to use it from another
  module`).
- A public module variable can be read and changed from other modules.
- A member (field, method, constructor, property, accessor) with no word is **private**: only its type's own code
  (methods, constructor, destructor, accessors, lambdas in them, `extend` methods of the same module) may use it, on any
  value of the type. `internal` lets any code of the module use it; `public` any code. The library's modules (`okay.*`)
  are one module for `internal`. Using a member that is not visible is OS2190 (it names the member and where it is
  declared). Struct literals, `with` and `P(a, b)` made from the fields set only fields visible where they are written;
  `P(args)` needs the constructor visible.
- `protected` is refused (OS2191: types do not inherit); one word per declaration (OS2192); a destructor takes none
  (OS2192); a method implementing an interface's must be `public`, and an interface's methods take none (OS2192); an
  accessor cannot be more visible than its property (OS2192).
- okay.meta sees only the fields visible where it is asked (an interface's default body that a type lists is that
  type's own code: json.Fields, Equality and the others see every field).

## The main function

Status: **Implemented**.

- A program has one start: its top-level statements ([Program files](#program-files)), or exactly one
  `function main()` or `function main() -> int` (either may add `throws E`) in the file you build, with or without a
  `module` line. Both is OS2110; neither is OS2014 (`nothing to run`). Parameters (`main takes no parameters`) or
  another result type (`main returns int or nothing`) are OS2014.
- `function main()` ends with exit code 0; `function main() -> int` with the returned number. Arguments and the environment come from
  `okay.os` (`os.Args()`, `os.Env(..)`). `os.Exit(code)` ends the program at once.
- `main` may throw (`function main() throws E`): an error that leaves it is written on standard error with its place, and
  the program ends with exit code 1 ([details](Functions-and-Control-Flow#a-main-that-throws)).

## Built-in functions

Status: **Implemented**. These need no import.

| Function | What it does |
|---|---|
| `print(x)` | writes one integer, float, `bool`, `char` or `string_view` and a newline (round E3: also anything with text: a `string`, an enum, an array, a `List`, a `Map`, a `T?`, a struct with `AppendText`); `print()` only a newline; `print(a, b, ..)` writes the values with a space between them, as `print($"{a} {b} ..")` (2026-12-10; the script VM writes the same); anything else is OS2002 |
| `panic(message)` | ends the program with `panic: message`, a stack trace and exit code 70; the message is any text (a literal, a `string_view`, a `string`, `$".."`; since 2026-12-12), a number is OS2002 |
| `SizeOf<T>()` | the size of `T` in bytes, an `unsigned long` constant (an array size may be one directly, 2026-12-10) |
| `AlignOf<T>()` | the alignment of `T` in bytes (its address is always a multiple of it), an `unsigned long` constant (2026-12-10, design note 150) |
| `NeedsCleanup<T>()` | whether `T` needs cleanup, a `bool` constant |
| `Hash(x)` | an `unsigned long` hash of an integer, `bool`, `char`, `string_view`, a float (round E3), or anything with `x.Hash()`: a struct with `function Hash(this) -> unsigned long`, an array, an enum with values |
| `Equal(a, b)` | equality for map keys: numbers, `string_view`, or a struct with `Equals` |
| `CheckIndex(i, n)` | panics with "index out of bounds" unless `i < n` |
| `CleanupAt(p)` | in `unsafe`: runs the cleanup of the value `p` points at |

Floats print as the shortest text that reads back to the same value (`0.1`, `1.0`, `1e-6`, `1.2345678901234568e17`,
`nan`, `inf`, `-inf`, `-0.0`). Integers print in decimal, `bool` as `true`/`false`, `char` as its UTF-8 bytes.

## unsafe

Status: **Implemented**.

These need an `unsafe { }` block or an `unsafe` function (OS2009 otherwise): `&x` (address of a variable, field,
element), `*p` (read or write through a pointer), `p[i]`, `p[a..b]` (a slice from a pointer), `p + n`, `p - n` (in
elements), `q - p` (the elements between two pointers of one type), `as` between pointers and integers or two pointer types, calls of `unsafe` functions, calls of `extern "C"` functions and C function pointers,
`CleanupAt`, and the raw system calls `sys.Syscall0` to `sys.Syscall6` of `okay.arch.linux_x64`. Holding or copying a
pointer needs no `unsafe`. Round E8: slices, `ref` parameters, `math.Bits` and `export "C"` lists do most of what
pointers were used for, without `unsafe` ([Safe forms instead of pointers](Memory-Management#safe-forms-instead-of-pointers)).
See [Memory Management](Memory-Management).

```okayscript run
int x = 1
unsafe {
    ptr<int> p = &x
    *p = 9
}
print(x)
```

```output
9
```

## Attributes

Status: **Implemented** (round E3, 2026-12-05) on linux-x64, linux-arm64 and windows-x64; not in the script VM.

`@name` or `@name(arguments)` stands before a declaration: a struct, class, enum, enum case, interface, function,
method, constant, field or module variable (in a program file also before a top-level declaration). An argument is a
constant (a number, a text, `true` or `false`) or a plain word (`@json(skip)`). An attribute before anything else (a
statement, `extend`, `import`) is OS2130.

- **The compiler's own:** `@packed` before a struct lays its fields side by side with no padding (alignment 1);
  `@align(n)` (a power of two from 1 to 16) gives a struct at least that alignment, its size rounded up to it. Both only
  go before a struct (not a class); a `@packed` struct cannot hold a value of `okay.sync` (atomics need alignment).
  Unaligned fields are read and written by the normal instructions (x86-64 and ARM64 allow it for ordinary memory).
- **Declared ones:** `attribute name` (with `public` for other modules) declares an attribute a module uses; the compiler
  changes nothing for it, and [okay.meta](Standard-Library-Reference#okaymeta) can ask for it (`f.Has(@name)`,
  `f.Argument(@name, 0)`, `meta.Has<T>(@name)`). `@alias.name` names one of another module; an unqualified name is
  looked up in the module, then in the modules it imports (two of them declaring it is OS2130).
- **Words an attribute takes** (round E4): `attribute json(skip, required, names, strict)` lists the plain words it takes;
  any other word written with it (`@json(skp)`) is OS2141, so a misspelt word is a mistake, not ignored. An attribute
  declared without a list takes any word.
- **`@c_layout`** (the compiler's, 2026-12-10, design note 122) before a struct is the checked promise that it has
  C's layout and can be handed to C field by field: fields in the order written, each at the next offset its alignment
  allows, the size a multiple of the largest alignment (the System V and Windows x64 rule, which every struct already
  follows; the attribute keeps it so if the compiler ever reorders other structs). Each field must have a C type:
  numbers, `bool`, `char` (32 bits), plain enums (their number type), `ptr<T>`, C function pointers
  (`extern "C" (T) => R`), arrays of those and other `@c_layout` structs. Refused (OS2130, naming the field and what to
  use instead): `string`, `string_view`, slices, `List` and the other library types, classes, `weak`, function values,
  interface values, enums with data and `T?`, SIMD vectors, a struct without `@c_layout`; also `@c_layout` with
  `@packed` (C has no packed structs), on a struct with no fields or with a destructor, with arguments, or before
  anything but a struct. `@align(n)` may go with it (C's `_Alignas` on the first field gives the same layout).
- **`@zeroable`** (the compiler's, round E4) before a struct that has a constructor says that zero bytes are a value of
  it too, so a struct holding one can start as zeros (`T()`). `string` has it: its zero is the empty text.
- An unknown attribute, wrong arguments or a misplaced one is OS2130.

```okayscript run
attribute unit

@packed struct Header {
    public unsigned char tag
    public long size
}
@align(16) struct Slot {
    int value
}
struct Reading {
    @unit("C") double temperature
}

print(SizeOf<Header>())
print(SizeOf<Slot>())
Header h = Header { tag = 1, size = 42 }
print(h.size)
```

```output
9
16
42
```

```okayscript run
@c_layout
struct Record {
    public unsigned char kind
    public int length
    public double scale
    public bool done
}

print(SizeOf<Record>())
```

```output
24
```

`@section(".x")` from design note 1.4 is not added: nothing places code in sections of its own yet (**Planned**).

## What the compiler refuses

Every refusal is an error with a code; the compile stops at the first one and exits with code 2. The groups:

- **OS1001 to OS1003**: the text cannot be read (bad character, bad escape, number out of range), syntax, an
  imported file without a `module` line. Nesting deeper than 512 brackets, blocks or operators in one place is OS1002.
- **OS2001 to OS2031**: names, types, constants, control flow, imports, targets.
- **OS2040 to OS2042**: C interop.
- **OS2045 to OS2066**: methods, enums and `match`, generics, ownership and moves, interfaces, lambdas, operators,
  default values.
- **OS2080 to OS2088**: threads.
- **OS2089 to OS2095**: typed errors.
- **OS2096 to OS2098**: classes.
- **OS2099**: `when` (an unknown build constant or value, an `import` inside `when`).
- **OS2100**: a type name OkayScript does not have (the names before 2026-12-04, C++ spellings it lacks).
- **OS2101**: a declaration in the form before 2026-12-05 (the result type first, `Init`/`Cleanup` methods, `-> void`).
- **OS2102**: a library module under its old `std` name.
- **OS2103 to OS2109** (expressiveness round E1): an `if` value without `else`, a pattern name outside a condition, a
  value-less `throw`/`return` where a value is wanted, `from` cases, `with`, a branch value that looks into a value that
  ends with the branch, the removed `math.Wrapping*` calls.
- **OS2110 to OS2113**: program files and module files (`main` and top-level statements both, a statement in a module
  file, a function that uses a top-level variable, top-level statements in an object).
- **OS2120 to OS2125** (round E2): generic maths (an old `...F32` name, `Self` misplaced, a constraint-only interface as
  a value's type, `when T == type` outside a generic, an operation a constraint does not give, a struct listing a number
  constraint).
- **OS2130 to OS2135** (round E3): attributes, `okay.meta` misused, a field that cannot take part in what a type lists
  (Equality, Hashing, Ordered, Copying, Text; `==` on an enum with values), `math.Fieldwise` on mixed fields, enum
  reflection on the wrong kind of enum, a `T[E]` array indexed by a number.
- **OS2140, OS2141** (round E4): a library refused a type (`meta.Refuse`: a field okay.json or okay.binary has no form
  for), a word an attribute does not take.
- **OS2180 to OS2186** (round E8): `export "C"` lists (a target that is not this module's function or method, or
  has no one C form) and `defer` (not directly in a block, leaving its own code, a variable it uses moved, a view it
  uses).
- **OS2011**: "not in the language yet": a feature that is planned.

Three refusals that surprise people coming from C, C++ or C#:

```okayscript error=OS1002
module noternary

function main() {
    int a = 1
    print(a > 0 ? 1 : 2)
}
```

```text
noternary.okay:5:17: error OS1002: expected ')', found '?'
        print(a > 0 ? 1 : 2)
                    ^
```

```okayscript error=OS2011
module nosuffix

function main() {
    float x = 1.5f
}
```

```text
nosuffix.okay:4:15: error OS2011: a number suffix is not in the language: the type comes from where the number is used, or write `as`
        float x = 1.5f
                  ^
```

```okayscript error=OS2012
module noconcat

function main() {
    print("a" + "b")
}
```

```text
noconcat.okay:4:15: error OS2012: `+` needs integers, found string_view
        print("a" + "b")
                  ^
```

Full list with messages and fixes: [Common Errors and Solutions](Common-Errors-and-Solutions).

Sources: `okayscript/src/Lexer.cpp` (tokens, comments, string forms), `okayscript/native/src/ModuleParser.cpp`
(grammar, precedence, literal fixes), `okayscript/native/src/Check.cpp` (types, conversions, rules and codes),
`okayscript/native/src/Diag.hpp` (code list), `okayscript/native/src/Frontend.cpp` (import search),
`okayscript/native/tests/run/`, `okayscript/native/tests/bad/`, and `docs/scripting/okayscript_systems_design.md`
sections 1.4, 15.3, 16, 19, 22, 29, 35, 38 and 47 to 54.
