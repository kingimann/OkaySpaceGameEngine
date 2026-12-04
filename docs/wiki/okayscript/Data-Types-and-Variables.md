# Data Types and Variables

Every value in an OkayScript module file has a type that is known while compiling. This page covers the built-in
types (integers, floats, `bool`, `char`, `str`), the standard text type `String`, optional values `T?`, and how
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
- [str](#str)
- [String](#string)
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
| `i8` | 1 | -128 | 127 |
| `i16` | 2 | -32768 | 32767 |
| `i32` | 4 | -2147483648 | 2147483647 |
| `i64` | 8 | -9223372036854775808 | 9223372036854775807 |
| `u8` | 1 | 0 | 255 |
| `u16` | 2 | 0 | 65535 |
| `u32` | 4 | 0 | 4294967295 |
| `u64` | 8 | 0 | 18446744073709551615 |

`isize` and `usize` are the same types as `i64` and `u64` on all three targets. The old words `int`, `long`, `short`,
`sbyte`, `byte`, `uint`, `ulong`, `ushort` are aliases (`int` is `i32`, `byte` is `u8`, ...).

Signed integers are two's complement. Division truncates toward zero and the remainder takes the sign of the left
side. `>>` on a signed integer keeps the sign; on an unsigned one it shifts in zeros.

A whole-number literal takes the type of the place it goes to; with nothing to decide, it is `i32`. It must fit
that type (OS2003). See [Language Reference](Language-Reference#literals).

```okayscript run
module ints

void main() {
    i8 small = -5
    i32 mid = 1000
    print(small + mid)
    u8 byteValue = 200
    u64 wide = 1
    print(byteValue + wide)
    i64 big = 9223372036854775807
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

void main() {
    i8 a = 127
    i8 b = 1
    print(a + b)
}
```

```text
panic: integer overflow in i8 addition
  at main (overflow.okay:6:13)
```

With `okayscript build --release` these operations wrap around instead (two's complement):

```okayscript run flags=--release
module wraps

void main() {
    i32 a = 2147483647
    a++
    print(a)
    u8 b = 255
    b += 1
    print(b)
}
```

```output
-2147483648
0
```

Some checks stay on in every build: division and remainder by zero, `MIN / -1` (for example the smallest `i64`
divided by `-1`), and a shift count equal to or bigger than the width (`1 << 40` on an `i32`). To wrap on purpose in a
normal build, use `math.WrappingAdd`, `math.WrappingSub` and `math.WrappingMul` from `std.math` (two values of one
integer type):

```okayscript run
module wrapping
import std.math

void main() {
    u32 h = 4000000000
    print(math.WrappingAdd(h, 500000000 as u32))
    print(math.WrappingMul(h, 3 as u32))
}
```

```output
205032704
3410065408
```

## Mixing integer types

Status: **Implemented**.

- Two integers of the **same signedness** can be mixed: the narrower one widens (`i8 + i32` is an `i32`; `u8 + u64`
  is a `u64`). An `i8` can be stored in an `i16` without `as`.
- A signed and an unsigned integer cannot be mixed: OS2012 (`\`+\` mixes i32 and u32: convert one side with \`as\``).
- Storing a wider integer in a narrower one needs `as` (`i32 c = someI64` is OS2002).
- `as` between integers keeps the low bits: `300 as u8` is `44`, `-1 as u32` is `4294967295`.

```okayscript error=OS2012
module mixed

void main() {
    i32 a = 1
    u32 b = 2
    var c = a + b
}
```

```text
mixed.okay:6:15: error OS2012: `+` mixes i32 and u32: convert one side with `as`
        var c = a + b
                  ^
```

Fix: `var c = a + (b as i32)` or `var c = (a as u32) + b`.

## Floats

Status: **Implemented**.

`f32` (4 bytes) and `f64` (8 bytes) are IEEE 754 binary floats (`float` and `double` are aliases). A literal with a
`.` or an exponent is an `f64` unless the place it goes to is `f32`.

- `+ - * /`, unary `-`, and comparisons work. `%`, `++`, `--`, shifts and bit operators are refused on floats
  (OS2012).
- An `f32` widens to `f64` by itself. An integer becomes a float only with `as`; mixing an integer and a float is
  OS2012.
- Float to integer (`as`) truncates toward zero, saturates at the integer type's limits, and gives 0 for NaN.
- Floats never panic: `1.0 / 0.0` is `inf`, `0.0 / 0.0` is `nan`. `nan == nan` is `false`.
- `print` writes the shortest text that reads back to exactly the same value. Numbers with a decimal exponent from
  -5 to 16 are written plainly (`1.0`, `0.00001`); others in scientific form (`1e-6`, `1.2345678901234568e17`).

```okayscript run
module floats

void main() {
    f64 x = 3.7
    print(x as i32)
    print(1e300 as i32)
    f32 y = 1.1
    print(y)
    print(y as f64)
    print(10 as f64 / 4.0)
    print(0.1 + 0.2)
    f64 zero = 0.0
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
must be `bool`: an integer is not a condition (`if (n)` is OS2002; write `if (n != 0)`). `true as i32` is `1`; an
integer cannot become a `bool` with `as` (OS2016).

## char

Status: **Implemented**.

`char` is one Unicode scalar value (a code point from `U+0000` to `U+10FFFF`, not a surrogate), stored in 4 bytes.
Literals: `'a'`, `'é'`, `'\n'`, `'\u{1F600}'`.

- `char` compares with `char` (`==`, `<`, ...). `char` with an integer is refused (`'a' == 97` is OS2012;
  `'a' + 1` is OS2012).
- `c as u32` gives the code point. `u8 as char` always works. `u32 as char` panics with
  `invalid character value` when the number is not a valid character (a constant is OS2003). Any other integer
  conversion is OS2016 ("go through u32 first").
- `print` writes a `char` as UTF-8.

```okayscript run
module chars

void main() {
    char c = 'é'
    print(c as u32)
    print(65 as char)
    u32 v = 66
    print(v as char)
    print('\u{1F600}')
    print('z' > 'a')
}
```

```output
233
A
B
😀
true
```

## str

Status: **Implemented**.

`str` is a read-only view of UTF-8 text: a pointer and a length in bytes (16 bytes). String literals are `str`. A
`str` does not own its bytes, so it is cheap to copy and pass.

| Operation | Result |
|---|---|
| `s.length` or `s.Length()` | the length in **bytes**, a `u64` |
| `s[i]` | the byte at `i`, a `u8`; bounds checked (panic) |
| `s[a..b]`, `s[..b]`, `s[a..]` | a `str` of bytes `a` to `b - 1`; bounds checked, and must not cut a UTF-8 character (panic `string slice not on a character boundary`) |
| `s == t`, `s != t` | byte-for-byte equality (`<` and `>` are refused: OS2012) |
| `s.startsWith(t)`, `s.endsWith(t)` | `bool` |
| `s.find(t)` | the byte index of the first `t` in `s`, or `-1`; an `i64` |
| `foreach (c in s)` | each `char` (UTF-8 decoded); `foreach (i, c in s)` also gives the byte offset |
| `s.Data()` | the address of the first byte, a `ptr<u8>` (for `unsafe` code) |

A `str` cannot be changed (`s[0] = 65` is OS2019). There is no `+` on strings (OS2012); build text with a
[`String`](#string).

```okayscript run
module strs

void main() {
    str s = "héllo"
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

void main() {
    str s = "héllo"
    print(s[0..2])
}
```

```text
panic: string slice not on a character boundary (range 0..2, length 6)
  at main (cut.okay:5:12)
```

**Incomplete:** a `str` taken from a `String` (`AsStr()`, `Slice()`) points into the `String`'s memory, and the
compiler does not yet check that it is not used after the `String` changes or ends. Use such a `str` only while the
`String` is alive and unchanged.

## String

Status: **Implemented**. `String` (also written `string`) is in `std.text` and needs no import.

`String` owns a growable UTF-8 buffer on the heap. It is cleaned up (its memory freed) when its variable ends.

| Method | What it does |
|---|---|
| `String("text")` | a new `String` with that text |
| `Append(str)` | adds text |
| `Push(char)` | adds one character as UTF-8 |
| `PushByte(u8)` | adds one byte |
| `AppendI64(i64)`, `AppendU64(u64)`, `AppendF64(f64)` | adds a number as text (floats as `print` writes them) |
| `Length()` | length in bytes |
| `AsStr()` | a `str` view of the text |
| `Slice(from, to)` | a `str` view of bytes `from` to `to - 1` |
| `Equals(String)`, `Hash()` | so a `String` can be a `Map` key |
| `Clear()`, `Reserve(n)` | empties it; makes room for `n` bytes |

`text.ParseI64(s, ref out)` and `text.ParseF64(s, ref out)` (with `import std.text`) turn text into numbers and
return `false` for text that is not a number. Full list: [Standard Library Reference](Standard-Library-Reference).

```okayscript run
module strings
import std.text

void main() {
    String s = String("score: ")
    s.AppendI64(42)
    s.Push('!')
    print(s.AsStr())
    print(s.Length())
    i64 n = 0
    if (text.ParseI64("-17", ref n)) {
        print(n)
    }
    f64 f = 0.0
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

There is no `null`. A value that may be missing has the type `T?`, which is `Optional<T>` from `std.core`: an enum
with the cases `None` and `Has(T value)`. Take it apart with `match`:

```okayscript run
module optional

i32? Find(i32[4] items, i32 wanted) {
    foreach (i, v in items) {
        if (v == wanted) {
            return Optional<i32>.Has(i as i32)
        }
    }
    return Optional<i32>.None
}

void main() {
    i32[4] items = [5, 8, 13, 21]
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

## Sizes

`SizeOf<T>()` gives the size of a type in bytes, as a `u64` known while compiling.

```okayscript run
module sizes

void main() {
    print(SizeOf<i8>())
    print(SizeOf<bool>())
    print(SizeOf<char>())
    print(SizeOf<f32>())
    print(SizeOf<str>())
    print(SizeOf<ptr<u8>>())
    print(SizeOf<i32[]>())
    print(SizeOf<i32?>())
    print(SizeOf<String>())
    print(SizeOf<List<i32>>())
    print(SizeOf<(i32) => i32>())
}
```

```output
1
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

- A variable lives until the end of the block (`{ }`) it is declared in. Values that need cleanup (`String`, `List`,
  ...) are cleaned up there, newest first ([Memory Management](Memory-Management)).
- A variable's type never changes: `var x = 1` then `x = "s"` is OS2002.
- A name can be declared only once in a function: an inner block cannot declare a name the outer one already has
  (OS2004). There is no shadowing.
- A variable declared in a `for` loop's first part lives only inside the loop; using it after the loop is OS2001.
- Parameters are read-only unless they are `ref` (OS2006 when assigned); `foreach` names are read-only too.

```okayscript error=OS2004
module noshadow

void main() {
    i32 x = 1
    {
        i32 x = 2
    }
}
```

```text
noshadow.okay:6:13: error OS2004: `x` is already defined (line 4)
            i32 x = 2
                ^
```

## Used before set

Status: **Implemented**.

A variable declared without a value must be set on **every** path before it is read. The compiler follows `if`,
`else`, loops, `break`, `continue`, `return`, `switch`, `match` and `try` blocks to prove it; otherwise OS2007.

```okayscript error=OS2007
module beforeset

void main() {
    i32 x
    i32 y = 2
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

Fix: give it a value when it is declared (`i32 x = 0`), or add an `else` that sets it too.

## Constants

Status: **Implemented**.

`const NAME = value` and `const T NAME = value`, at module level or inside a function. The value is worked out while
compiling: literals, other constants, arithmetic, `SizeOf<T>()`. A constant cannot be assigned (OS2022) or lent with
`ref` (OS2022), and a name cannot hide a module constant (OS2004).

- Without a type, a constant acts like a literal: `const N = 4` takes the type it is used as (so it can be an array
  size and an `i64` and a `u8` in different places).
- With a type, it has that type and must fit (OS2003).
- A constant worked out from itself is OS2020; a value that is not known while compiling is OS2020.
- Array sizes and `case` values must be constants.

```okayscript run
module consts

const N = 3
const i64 KB = 1 << 10
const LIMIT = N * 100

void main() {
    i32[N] cells = [1, 2, 3]
    print(cells[N - 1])
    print(KB * 4)
    u16 limit = LIMIT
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
- It cannot hold a value that needs cleanup (`String`, `List`, ...): OS2060. A class reference written `T?` is the
  exception ([Structures and Objects](Structures-and-Objects)).
- `public` module variables can be read and changed from other modules.
- In a program with threads, a module variable used by a spawned function must be `threadlocal` or synchronized
  (OS2084); see [Multithreading and Async](Multithreading-and-Async).

```okayscript run
module globals

i32 calls
i64[4] history

void Note(i64 v) {
    history[calls] = v
    calls += 1
}

void main() {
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

`var x = e` gives `x` the type of `e`. A whole-number literal alone gives `i32`, a float literal `f64`, a character
literal `char`, a string literal `str`, `true`/`false` `bool`. Write the type when you want another one
(`i64 total = 0`, `u8 b = 7`). `var` needs a value: `var x` alone is OS1002.

```okayscript run
module inference

void main() {
    var a = 5
    var b = 1.5
    var c = 'x'
    var d = "hi"
    var e = true
    var f = a as i64 * 3000000000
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
`okayscript/native/src/Lower.cpp` (overflow checks), `okayscript/std/core.okay` (printing, `Optional`),
`okayscript/std/text.okay` (`String`, parsing), `okayscript/std/math.okay` (wrapping operations),
`okayscript/native/tests/run/` (`ints_*`, `float_*`, `char_*`, `str_*`, `string_basic`, `widening`, `casts`,
`release_wrap`), `okayscript/native/tests/panic/`, `okayscript/native/tests/bad/`, and
`docs/scripting/okayscript_systems_design.md` sections 15.3, 16, 19 and 22.
