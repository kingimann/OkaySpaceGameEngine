# Data Types and Variables

Every value in an OkayScript module file has a type that is known while compiling. This page covers the built-in
types (integers, floats, `bool`, `char`, `string_view`), the standard text type `string`, optional values `T?`, and how
variables, constants and module variables are declared, set and checked. Arrays, slices, lists and maps are on
[Arrays and Collections](Arrays-and-Collections); structs, enums and classes on
[Structures and Objects](Structures-and-Objects); pointers on [Memory Management](Memory-Management).

Contents

- [Integers](#integers)
- [Integer overflow](#integer-overflow)
- [Mixing integer types](#mixing-integer-types)
- [Floats](#floats)
- [bool](#bool)
- [char](#char)
- [string_view](#string_view)
- [string](#string)
- [Optional values T?](#optional-values-t)
- [Sizes](#sizes)
- [Variables](#variables)
- [Used before set](#used-before-set)
- [Constants](#constants)
- [Module variables](#module-variables)
- [Type inference with var](#type-inference-with-var)

## Integers

Status: **Implemented** (linux-x64, linux-arm64, windows-x64).

| Type | Bytes | Smallest | Largest |
|---|---|---|---|
| `signed char` | 1 | -128 | 127 |
| `short` | 2 | -32768 | 32767 |
| `int` | 4 | -2147483648 | 2147483647 |
| `long` | 8 | -9223372036854775808 | 9223372036854775807 |
| `unsigned char` | 1 | 0 | 255 |
| `unsigned short` | 2 | 0 | 65535 |
| `unsigned int` | 4 | 0 | 4294967295 |
| `unsigned long` | 8 | 0 | 18446744073709551615 |

**The sizes are guaranteed.** Every integer type has the size in this table on every target (linux-x64, linux-arm64,
windows-x64), whatever C or C++ uses on that system. In particular `long` and `unsigned long` are 64-bit everywhere,
unlike C++ on Windows, where `long` is 32-bit.

- The names are the C++ names. A name of two words (`unsigned int`, `signed char`, `unsigned long`, ...) is one type,
  written the same way everywhere a type can appear: `List<unsigned char>`, `unsigned int[4]`, `ptr<unsigned char>`,
  `x as unsigned long`, `SizeOf<unsigned short>()`.
- `signed char` and `unsigned char` are 8-bit **integers**, not characters: they print as numbers. A character is a
  [`char`](#char).
- OkayScript has exactly these names. `signed` or `unsigned` alone, `long long`, `short int`, `long double`, and the
  short names used before 2026-12-04 (`i8` ... `i64`, `u8` ... `u64`, `isize`, `usize`, `f32`, `f64`, `str`, `String`,
  `byte`, `uint`, `ulong`, ...) are refused with **OS2100**, which says what to write
  ([Common Errors and Solutions](Common-Errors-and-Solutions#os2100-not-a-type-name-in-okayscript)).

```okayscript error=OS2100
module oldname

function main() {
    unsigned long n = 5
    i32 count = 3
}
```

```text
oldname.okay:5:5: error OS2100: `i32` is not a type in OkayScript any more: write `int`
        i32 count = 3
        ^
```

Signed integers are two's complement. Division truncates toward zero and the remainder takes the sign of the left
side. `>>` on a signed integer keeps the sign; on an unsigned one it shifts in zeros.

A whole-number literal takes the type of the place it goes to; with nothing to decide, it is `int`. It must fit
that type (OS2003). See [Language Reference](Language-Reference#literals).

```okayscript run
module ints

function main() {
    signed char small = -5
    int mid = 1000
    print(small + mid)
    unsigned char byteValue = 200
    unsigned long wide = 1
    print(byteValue + wide)
    long big = 9223372036854775807
    print(big)
    print(-7 / 2)
    print(-7 % 3)
    print(-16 >> 2)
}
```

```output
995
201
9223372036854775807
-3
-1
-4
```

## Integer overflow

Status: **Implemented**.

In a normal build, `+`, `-`, `*`, unary `-`, `++`, `--` and `+= -= *=` check that the result fits. When it does not,
the program panics (exit code 70):

```okayscript panic
module overflow

function main() {
    signed char a = 127
    signed char b = 1
    print(a + b)
}
```

```text
panic: integer overflow in signed char addition
  at main (main.okay:6:13)
```

With `okayscript build --release` these operations wrap around instead (two's complement):

```okayscript run flags=--release
module wraps

function main() {
    int a = 2147483647
    a++
    print(a)
    unsigned char b = 255
    b += 1
    print(b)
}
```

```output
-2147483648
0
```

Some checks stay on in every build: division and remainder by zero, `MIN / -1` (for example the smallest `long`
divided by `-1`), and a shift count equal to or bigger than the width (`1 << 40` on an `int`). To wrap on purpose in a
normal build, use the wrapping operators `a +% b`, `a -% b` and `a *% b` (and `+%=`, `-%=`, `*%=`; **Implemented**,
native compiler, all three targets, expressiveness round E1). They take whole numbers with the same rules as `+`
(the narrower side widens; a float is OS2012) and cut the result to the type's width (two's complement). They replace
`math.WrappingAdd`, `WrappingSub` and `WrappingMul`, which are refused with OS2109; `scripts/okayscript_migrate_types.py`
rewrites old calls. The script VM does not have them.

```okayscript run
module wrapping
import okay.math

function main() {
    unsigned int h = 4000000000
    print(h +% 500000000)
    print(h *% 3)
}
```

```output
205032704
3410065408
```

## Mixing integer types

Status: **Implemented**.

- Two integers of the **same signedness** can be mixed: the narrower one widens (`signed char + int` is an `int`; `unsigned char + unsigned long`
  is an `unsigned long`). A `signed char` can be stored in a `short` without `as`.
- A signed and an unsigned integer cannot be mixed: OS2012 (`\`+\` mixes int and unsigned int: convert one side with \`as\``).
- Storing a wider integer in a narrower one needs `as` (`int c = someLong` is OS2002).
- `as` between integers keeps the low bits: `300 as unsigned char` is `44`, `-1 as unsigned int` is `4294967295`.

```okayscript error=OS2012
module mixed

function main() {
    int a = 1
    unsigned int b = 2
    var c = a + b
}
```

```text
mixed.okay:6:15: error OS2012: `+` mixes int and unsigned int: convert one side with `as`
        var c = a + b
                  ^
```

Fix: `var c = a + (b as int)` or `var c = (a as unsigned int) + b`.

## Floats

Status: **Implemented**.

`float` (4 bytes, IEEE 754 binary32) and `double` (8 bytes, IEEE 754 binary64) are the floating point types, the same
on every target. There is no `long double` (OS2100: write `double`). A literal with a `.` or an exponent is a `double`
unless the place it goes to is `float`.

- `+ - * /`, unary `-`, and comparisons work. `%`, `++`, `--`, shifts and bit operators are refused on floats
  (OS2012).
- A `float` widens to `double` by itself. An integer becomes a float only with `as`; mixing an integer and a float is
  OS2012.
- Float to integer (`as`) truncates toward zero, saturates at the integer type's limits, and gives 0 for NaN.
- Floats never panic: `1.0 / 0.0` is `inf`, `0.0 / 0.0` is `nan`. `nan == nan` is `false`.
- `print` writes the shortest text that reads back to exactly the same value. Numbers with a decimal exponent from
  -5 to 16 are written plainly (`1.0`, `0.00001`); others in scientific form (`1e-6`, `1.2345678901234568e17`).

```okayscript run
module floats

function main() {
    double x = 3.7
    print(x as int)
    print(1e300 as int)
    float y = 1.1
    print(y)
    print(y as double)
    print(10 as double / 4.0)
    print(0.1 + 0.2)
    double zero = 0.0
    print(1.0 / zero)
    print(zero / zero)
    print(-0.0)
    print(0.00001)
    print(0.000001)
}
```

```output
3
2147483647
1.1
1.100000023841858
2.5
0.30000000000000004
inf
nan
-0.0
0.00001
1e-6
```

Maths functions (`math.Sqrt`, `math.Sin`, `math.Pow`, ...) are on
[Standard Library Reference](Standard-Library-Reference).

## bool

Status: **Implemented**.

`bool` is `true` or `false` (1 byte). Conditions of `if`, `while` and `for`, and the operands of `&&`, `||`, `!`,
must be `bool`: an integer is not a condition (`if (n)` is OS2002; write `if (n != 0)`). `true as int` is `1`; an
integer cannot become a `bool` with `as` (OS2016).

## char

Status: **Implemented**.

`char` is one Unicode scalar value: a code point from `U+0000` to `U+10FFFF`, not a surrogate (`U+D800` to `U+DFFF`).
It is stored in 4 bytes as an unsigned number (its value is never negative), on every target. Text (`string_view`,
`string`) is UTF-8, so one `char` takes 1 to 4 bytes of text. Literals: `'a'`, `'é'`, `'\n'`, `'\u{1F600}'`.

This is not C++'s `char`: there `char` is one byte and may be signed or unsigned. In OkayScript the 8-bit integers are
`signed char` and `unsigned char`, and they are numbers, not characters.

- `char` compares with `char` (`==`, `<`, ...). `char` with an integer is refused (`'a' == 97` is OS2012;
  `'a' + 1` is OS2012).
- `c as unsigned int` gives the code point. `unsigned char as char` always works. `unsigned int as char` panics with
  `invalid character value` when the number is not a valid character (a constant is OS2003). Any other integer
  conversion is OS2016 ("go through unsigned int first").
- `print` writes a `char` as UTF-8.

```okayscript run
module chars

function main() {
    char c = 'é'
    print(c as unsigned int)
    print(65 as char)
    unsigned int v = 66
    print(v as char)
    print('\u{1F600}')
    print('z' > 'a')
    unsigned char b = 66
    print(b)
}
```

```output
233
A
B
😀
true
66
```

## string_view

Status: **Implemented**.

`string_view` is a read-only view of UTF-8 text: a pointer and a length in bytes (16 bytes). String literals are `string_view`. A
`string_view` does not own its bytes, so it is cheap to copy and pass.

| Operation | Result |
|---|---|
| `s.length` or `s.Length()` | the length in **bytes**, an `unsigned long` |
| `s[i]` | the byte at `i`, an `unsigned char`; bounds checked (panic) |
| `s[a..b]`, `s[..b]`, `s[a..]` | a `string_view` of bytes `a` to `b - 1`; bounds checked, and must not cut a UTF-8 character (panic `string slice not on a character boundary`) |
| `s == t`, `s != t` | byte-for-byte equality (`<` and `>` are refused: OS2012) |
| `s.startsWith(t)`, `s.endsWith(t)` | `bool` |
| `s.find(t)` | the byte index of the first `t` in `s`, or `-1`; a `long` |
| `foreach (c in s)` | each `char` (UTF-8 decoded); `foreach (i, c in s)` also gives the byte offset |
| `s.Data()` | the address of the first byte, a `ptr<unsigned char>` (for `unsafe` code) |

A `string_view` cannot be changed (`s[0] = 65` is OS2019). There is no `+` on strings (OS2012); build text with a
[`string`](#string).

```okayscript run
module strs

function main() {
    string_view s = "héllo"
    print(s.length)
    print(s[0])
    print(s[0..1])
    print(s.startsWith("hé"))
    print(s.find("llo"))
    print(s == "héllo")
    foreach (i, c in "aé!") {
        print(i)
        print(c)
    }
}
```

```output
6
104
h
true
3
true
0
a
1
é
3
!
```

Cutting a character in two panics:

```okayscript panic
module cut

function main() {
    string_view s = "héllo"
    print(s[0..2])
}
```

```text
panic: string slice not on a character boundary (range 0..2, length 6)
  at main (cut.okay:5:12)
```

**Incomplete:** a `string_view` taken from a `string` (`AsStr()`, `Slice()`) points into the `string`'s memory, and the
compiler does not yet check that it is not used after the `string` changes or ends. Use such a `string_view` only while the
`string` is alive and unchanged.

## string

Status: **Implemented**. `string` is in `okay.text` and needs no import. (Before 2026-12-04 it was called `String`;
that name is now refused with OS2100.)

`string` owns a growable UTF-8 buffer on the heap. It is cleaned up (its memory freed) when its variable ends.

| Method | What it does |
|---|---|
| `string("text")` | a new `string` with that text |
| `Append(string_view)` | adds text |
| `Push(char)` | adds one character as UTF-8 |
| `PushByte(unsigned char)` | adds one byte |
| `AppendI64(long)`, `AppendU64(unsigned long)`, `AppendF64(double)` | adds a number as text (floats as `print` writes them) |
| `Length()` | length in bytes |
| `AsStr()` | a `string_view` view of the text |
| `Slice(from, to)` | a `string_view` view of bytes `from` to `to - 1` |
| `Equals(string)`, `Hash()` | so a `string` can be a `Map` key |
| `Clear()`, `Reserve(n)` | empties it; makes room for `n` bytes |

`text.ParseI64(s, ref out)` and `text.ParseF64(s, ref out)` (with `import okay.text`) turn text into numbers and
return `false` for text that is not a number. Full list: [Standard Library Reference](Standard-Library-Reference).

```okayscript run
module strings
import okay.text

function main() {
    string s = string("score: ")
    s.AppendI64(42)
    s.Push('!')
    print(s.AsStr())
    print(s.Length())
    long n = 0
    if (text.ParseI64("-17", ref n)) {
        print(n)
    }
    double f = 0.0
    print(text.ParseF64("not a number", ref f))
}
```

```output
score: 42!
10
-17
false
```

## Optional values T?

Status: **Implemented**.

There is no `null`. A value that may be missing has the type `T?`, which is `Optional<T>` from `okay.core`: an enum
with the cases `None` and `Has(T value)`. Take it apart with `match`:

```okayscript run
module optional

function Find(int[4] items, int wanted) -> int? {
    foreach (i, v in items) {
        if (v == wanted) {
            return Optional<int>.Has(i as int)
        }
    }
    return Optional<int>.None
}

function main() {
    int[4] items = [5, 8, 13, 21]
    match (Find(items, 13)) {
        Has(at) => print(at)
        None => print("not found")
    }
    match (Find(items, 4)) {
        Has(at) => print(at)
        None => print("not found")
    }
}
```

```output
2
not found
```

`T?` is also what `x as SomeStruct` gives on an interface value and what reading a `weak` field gives
([Structures and Objects](Structures-and-Objects)).

### Shorter optionals

Status: **Implemented** in the native compiler (linux-x64, linux-arm64, windows-x64), expressiveness round E1
(2026-12-05). The script VM does not have these forms.

- A `T` where a `T?` is wanted becomes `Has(it)`: `return i`, `T? x = v`, an argument, a field. A value that needs
  cleanup moves in, as it would into `Optional<T>.Has(v)`.
- `None` alone where a `T?` is wanted (`return None`, `long? x = None`). With nothing to say which `T?`, it is OS2053.
- `a ?? b`: the value inside `a`, or `b` when `a` is None. `b` is worked out only then; it may be a `T` (the result is a
  `T`), a `T?` (the result is a `T?`) or `throw E.Case`. The value inside `a` moves out of it.
- `a?.field`, `a?.Method(..)`: the field or the method's result as a `U?`, None when `a` is None (the rest of the chain
  is not run). When the field or result is a `U?` already, it is not wrapped twice. A method that gives nothing runs only
  when `a` holds a value.
- `x is Has(v)` and `x is None` test an optional (any enum: `t is Token.Number(n)`). A pattern that names a value (`v`)
  may stand only as a test of an `if` or `while` condition, alone or joined with `&&`; the name is seen by the tests after
  it and by the part the condition guards (OS2104 elsewhere). The name points into `x`: once `x` is changed, moved or lent
  with `ref`, the name cannot be used any more (OS2059).

```okayscript run
module optional_sugar

function Find(int[4] items, int wanted) -> int? {
    foreach (i, v in items) {
        if (v == wanted) {
            return i as int
        }
    }
    return None
}

struct Box2 {
    long w
    long h
    function Area() -> long {
        return w * h
    }
}

function main() {
    int[4] items = [5, 8, 13, 21]
    print(Find(items, 13) ?? -1)
    print(Find(items, 4) ?? -1)
    if (Find(items, 21) is Has(at) && at > 1) {
        print(at)
    }
    Box2? b = Box2 { w = 3, h = 4 }
    print(b?.Area() ?? 0)
    Box2? none = None
    print(none?.w ?? -1)
    print(none is None)
}
```

```output
2
-1
3
12
-1
true
```

## Sizes

Status: **Implemented**. These sizes are the same on every target (linux-x64, linux-arm64, windows-x64).

| Type | Bytes | What it holds |
|---|---|---|
| `signed char`, `unsigned char` | 1 | an 8-bit integer (a number, not a character) |
| `short`, `unsigned short` | 2 | a 16-bit integer |
| `int`, `unsigned int` | 4 | a 32-bit integer |
| `long`, `unsigned long` | 8 | a 64-bit integer (also on Windows) |
| `float` | 4 | IEEE 754 binary32 |
| `double` | 8 | IEEE 754 binary64 |
| `bool` | 1 | `true` or `false` |
| `char` | 4 | one Unicode scalar value, unsigned |
| `string_view` | 16 | a pointer and a length (UTF-8 bytes) |
| `string` | 24 | owned UTF-8 text on the heap |
| `ptr<T>` | 8 | an address |
| `T[]` (slice) | 16 | a pointer and a length |

Signed integers are two's complement. `SizeOf<T>()` gives the size of a type in bytes, as an `unsigned long` known
while compiling.

```okayscript run
module sizes

function main() {
    print(SizeOf<signed char>())
    print(SizeOf<long>())
    print(SizeOf<bool>())
    print(SizeOf<char>())
    print(SizeOf<float>())
    print(SizeOf<string_view>())
    print(SizeOf<ptr<unsigned char>>())
    print(SizeOf<int[]>())
    print(SizeOf<int?>())
    print(SizeOf<string>())
    print(SizeOf<List<int>>())
    print(SizeOf<(int) => int>())
}
```

```output
1
8
1
4
4
16
8
16
8
24
24
16
```

## Variables

Status: **Implemented**.

```text
T name = value      a variable of type T
T name              a variable of type T with no value yet (it must be set before it is read)
var name = value    a variable whose type is the value's type
```

- A variable lives until the end of the block (`{ }`) it is declared in. Values that need cleanup (`string`, `List`,
  ...) are cleaned up there, newest first ([Memory Management](Memory-Management)).
- A variable's type never changes: `var x = 1` then `x = "s"` is OS2002.
- A name can be declared only once in a function: an inner block cannot declare a name the outer one already has
  (OS2004). There is no shadowing.
- A variable declared in a `for` loop's first part lives only inside the loop; using it after the loop is OS2001.
- Parameters are read-only unless they are `ref` (OS2006 when assigned); `foreach` names are read-only too.

```okayscript error=OS2004
module noshadow

function main() {
    int x = 1
    {
        int x = 2
    }
}
```

```text
noshadow.okay:6:13: error OS2004: `x` is already defined (line 4)
            int x = 2
                ^
```

## Used before set

Status: **Implemented**.

A variable declared without a value must be set on **every** path before it is read. The compiler follows `if`,
`else`, loops, `break`, `continue`, `return`, `switch`, `match` and `try` blocks to prove it; otherwise OS2007.

```okayscript error=OS2007
module beforeset

function main() {
    int x
    int y = 2
    if (y > 1) {
        x = 1
    }
    print(x)
}
```

```text
beforeset.okay:9:11: error OS2007: `x` is used before it is set
        print(x)
              ^
```

Fix: give it a value when it is declared (`int x = 0`), or add an `else` that sets it too.

## Constants

Status: **Implemented**.

`const NAME = value` and `const T NAME = value`, at module level or inside a function. The value is worked out while
compiling: literals, other constants, arithmetic, `SizeOf<T>()`. A constant cannot be assigned (OS2022) or lent with
`ref` (OS2022), and a name cannot hide a module constant (OS2004).

- Without a type, a constant acts like a literal: `const N = 4` takes the type it is used as (so it can be an array
  size and a `long` and an `unsigned char` in different places).
- With a type, it has that type and must fit (OS2003).
- A constant worked out from itself is OS2020; a value that is not known while compiling is OS2020.
- Array sizes and `case` values must be constants.

```okayscript run
module consts

const N = 3
const long KB = 1 << 10
const LIMIT = N * 100

function main() {
    int[N] cells = [1, 2, 3]
    print(cells[N - 1])
    print(KB * 4)
    unsigned short limit = LIMIT
    print(limit)
}
```

```output
3
4096
300
```

## Module variables

Status: **Implemented**.

A variable declared outside any function belongs to the module and lives as long as the program.

- `T name = value`, `T name` (starts as zero), or `var name = value`. The starting value must be known while compiling
  (OS2020).
- It cannot hold a value that needs cleanup (`string`, `List`, ...): OS2060. A class reference written `T?` is the
  exception ([Structures and Objects](Structures-and-Objects)).
- `public` module variables can be read and changed from other modules.
- In a program with threads, a module variable used by a spawned function must be `threadlocal` or synchronized
  (OS2084); see [Multithreading and Async](Multithreading-and-Async).

```okayscript run
module globals

int calls
long[4] history

function Note(long v) {
    history[calls] = v
    calls += 1
}

function main() {
    Note(10)
    Note(20)
    print(calls)
    print(history[1])
    print(history[3])
}
```

```output
2
20
0
```

## Type inference with var

Status: **Implemented**.

`var x = e` gives `x` the type of `e`. A whole-number literal alone gives `int`, a float literal `double`, a character
literal `char`, a string literal `string_view`, `true`/`false` `bool`. Write the type when you want another one
(`long total = 0`, `unsigned char b = 7`). `var` needs a value: `var x` alone is OS1002.

```okayscript run
module inference

function main() {
    var a = 5
    var b = 1.5
    var c = 'x'
    var d = "hi"
    var e = true
    var f = a as long * 3000000000
    print(a)
    print(b)
    print(c)
    print(d)
    print(e)
    print(f)
}
```

```output
5
1.5
x
hi
true
15000000000
```

Sources: `okayscript/native/src/Check.cpp` (types, `Resolve`, `Cast`, literal fitting, definite assignment),
`okayscript/native/src/Lower.cpp` (overflow checks), `okayscript/okay/core.okay` (printing, `Optional`),
`okayscript/okay/text.okay` (`string`, parsing), `okayscript/okay/math.okay` (wrapping operations),
`okayscript/native/tests/run/` (`ints_*`, `float_*`, `char_*`, `str_*`, `string_basic`, `widening`, `casts`,
`release_wrap`), `okayscript/native/tests/panic/`, `okayscript/native/tests/bad/`, and
`docs/scripting/okayscript_systems_design.md` sections 15.3, 16, 19 and 22.
