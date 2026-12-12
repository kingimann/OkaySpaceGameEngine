# Data Types and Variables

Every value in an OkayScript module file has a type that is known while compiling. This page covers the built-in
types (integers, floats, `bool`, `char`, `string_view`), the standard text type `string`, optional values `T?`, the
`dynamic` type for data whose shape is known only while running (JSON), and how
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
- [dynamic: values whose kind is known while running](#dynamic-values-whose-kind-is-known-while-running)
- [Sizes](#sizes)
- [Variables](#variables)
- [Used before set](#used-before-set)
- [Constants](#constants)
- [Module variables](#module-variables)
- [Type inference with var](#type-inference-with-var)

## Integers

Status: **Implemented** (linux-x64, linux-arm64, windows-x64). Since 2026-12-08 the command-line script runner
(`okayscript script`) has these types too, with the same ranges, overflow panics, division and printing as a compiled
program ([Scripts and Programs](Scripts-and-Programs#the-same-text-the-same-numbers)); game scripts in the engine still
keep every number as a 32-bit float. The script runner does not yet refuse a mix the compiler refuses (`int` with
`unsigned int`): it takes the wider type.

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
signed char a = 127
signed char b = 1
print(a + b)
```

```text
panic: integer overflow in signed char addition
  at main (main.okay:3:9)
```

With `okayscript build --release` these operations wrap around instead (two's complement):

```okayscript run flags=--release
int a = 2147483647
a++
print(a)
unsigned char b = 255
b += 1
print(b)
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
rewrites old calls. The script VM (`okayscript script`) has them since 2026-12-10, with the same results (design note
142); in the engine's game scripts they are `+`, `-` and `*` on its 32-bit floats.

```okayscript run
unsigned int h = 4000000000
print(h +% 500000000)
print(h *% 3)
```

```output
205032704
3410065408
```

### Checked and saturating arithmetic

Status: **Implemented** in the native compiler, all three targets (design note 116, 2026-12-09); in `okayscript script`
too, with the same answers: the Checked and Saturating functions since design note 230, the Overflows tests,
`MinValue<T>()`, `MaxValue<T>()` and `Narrow<To>(x)` since design note 240 (2026-12-12). Since design note 241 a script
also reads a type argument of two words (`MaxValue<unsigned char>()`), and a call whose T only literals decide takes
the type its value goes to, as natively: `long x = math.SaturatingAdd(2147483647, 5)` adds two longs, and with nowhere
to go (`print(math.SaturatingAdd(9223372036854775807, 5))`) a literal past int is OS2003 on both sides.

When a result that does not fit is something the program must handle, not a bug to stop on, okay.math has functions
that neither panic nor wrap, in any build, for every integer type:

- `math.CheckedAdd(a, b)`, `CheckedSub`, `CheckedMul`, `CheckedDiv` give a `T?`: the result, or `None` when it is no
  value of the type (`CheckedDiv`: a zero divisor, or the smallest signed value divided by -1).
- `math.SaturatingAdd(a, b)`, `SaturatingSub`, `SaturatingMul` give the result, or the nearest value the type has.
- `math.AddOverflows(a, b)`, `SubOverflows`, `MulOverflows`, `DivOverflows` give only the `bool`.
- `math.MinValue<T>()` and `math.MaxValue<T>()` are the type's limits, as constants.
- `math.Narrow<To>(x)` converts to a smaller or differently signed integer type and gives `None` when `x` is not a
  value of it (`x as To` keeps the low bits and says nothing).

Both operands have one type (a literal takes the other side's). The tests cost a few instructions and no loop: for
64-bit operands the compiler reads the CPU's overflow or carry flag after the operation (x86-64 and ARM64); narrower
types are worked out exactly in 64 bits and compared.

```okayscript run
import okay.math

function Show(int? v) {
    match (v) {
        Has(x) => print(x)
        None => print("none")
    }
}

int big = 2000000000
Show(math.CheckedAdd(big, big))
Show(math.CheckedAdd(big, 5))
Show(math.CheckedDiv(big, 0))
print(math.SaturatingAdd(big, big))
print(math.SaturatingSub(-big, big))
print(math.MulOverflows(big, 2))

unsigned char level = 250
print(math.SaturatingAdd(level, 10))
print(math.MaxValue<short>())

int wide = 300
match (math.Narrow<unsigned char>(wide)) {
    Has(b) => print(b)
    None => print("300 is not an unsigned char")
}
print(math.Narrow<unsigned char>(200) ?? 0)
```

```output
none
2000000005
none
2147483647
-2147483648
true
255
32767
300 is not an unsigned char
200
```

A float is refused (OS2002, or OS2124 for the generic functions); `math.Narrow` is for whole numbers (a float to a
whole number is `x as T`, which stops at the type's limits).

### Bit functions

Status: **Implemented** in the native compiler, all three targets (design note 116, 2026-12-09); the script VM does
not have them.

Besides the operators `& | ^ ~ << >>`, okay.math has the bit operations that are one instruction on a CPU, for
every integer type, in the value's own width:

| Call | Gives |
|---|---|
| `math.CountOnes(x)` | how many bits are 1, an `int` |
| `math.LeadingZeros(x)` | the 0 bits above the highest 1 bit, an `int` (the width for 0: 8, 16, 32 or 64) |
| `math.TrailingZeros(x)` | the 0 bits below the lowest 1 bit, an `int` (the width for 0) |
| `math.RotateLeft(x, n)`, `math.RotateRight(x, n)` | the bits turned round by `n` places; what leaves one end comes in at the other. `n` is taken modulo the width, so a negative `n` turns the other way |
| `math.SwapBytes(x)` | the bytes in the opposite order (a 4-byte big-endian number read on a little-endian machine) |

On ARM64 each is one or two instructions (`clz`, `rbit`, `rev`, `ror`, and `cnt` for the count of ones). On x86-64
the rotates and the byte swap are one instruction, the zero counts are `bsr`/`bsf` with a fix for 0, and the count
of ones is about twenty plain instructions with no loop: the `popcnt` instruction is not in every x86-64 processor,
and a compiled program must run on all of them. With constant arguments the result is worked out while compiling.

```okayscript run
import okay.math

unsigned int flags = 0x00F0
print(math.CountOnes(flags))
print(math.LeadingZeros(flags))
print(math.TrailingZeros(flags))
print(math.RotateLeft(flags, 28))
print(math.RotateRight(flags, 4))

unsigned char b = 0x81
print(math.RotateLeft(b, 1))
print(math.LeadingZeros(b))

unsigned int big = 0x11223344
print(math.SwapBytes(big) == 0x44332211)

long none = 0
print(math.TrailingZeros(none))
const assert(math.CountOnes(255) == 8, "worked out while compiling")
```

```output
4
24
4
15
15
3
0
true
64
```

A float or a `bool` is refused (OS2002).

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

Status: **Implemented**. `okayscript script` has `double` and `float` with these rules and this printing since
2026-12-08; game scripts in the engine keep 32-bit floats.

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

Status: **Implemented**. In `okayscript script` a `char` is a code point too (since 2026-12-08); in game scripts in
the engine it is text of one character.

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
char c = 'é'
print(c as unsigned int)
print(65 as char)
unsigned int v = 66
print(v as char)
print('\u{1F600}')
print('z' > 'a')
unsigned char b = 66
print(b)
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
| `s[i]` | the byte at `i`, an `unsigned char`; bounds checked (panic); the same in `okayscript script` since 2026-12-12 (it gave a one-character text there) |
| `s[a..b]`, `s[..b]`, `s[a..]` | a `string_view` of bytes `a` to `b - 1`; bounds checked, and must not cut a UTF-8 character (panic `string slice not on a character boundary`) |
| `s == t`, `s != t`, `<`, `<=`, `>`, `>=` | byte by byte (equality, and byte order, which for UTF-8 is code point order); a `string` on either side compares the same way, as its view (`name == "key"`, design note 101) |
| `s.StartsWith(t)`, `s.EndsWith(t)` | `bool` (round E5; before: `startsWith`, `endsWith`) |
| `s.Find(t)` | the byte index of the first `t` in `s`, or `-1`; a `long` (round E5; before: `find`). More text tools: [okay.text](Standard-Library-Reference#okaytext-prelude) |
| `foreach (c in s)` | each `char` (UTF-8 decoded); `foreach (i, c in s)` also gives the byte offset |
| `s.Data()` | the address of the first byte, a `ptr<unsigned char>` (for `unsafe` code) |

A `string_view` cannot be changed (`s[0] = 65` is OS2019). There is no `+` on strings (OS2012); build text with a
[`string`](#string).

```okayscript run
string_view s = "héllo"
print(s.length)
print(s[0])
print(s[0..1])
print(s.StartsWith("hé"))
print(s.Find("llo"))
print(s == "héllo")
foreach (i, c in "aé!") {
    print(i)
    print(c)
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
string_view s = "héllo"
print(s[0..2])
```

```text
panic: string slice not on a character boundary (range 0..2, length 6)
  at main (cut.okay:2:8)
```

A `string_view` taken from a `string` (`AsStr()`, `Slice()`) points into the `string`'s memory. Since round E5 the
compiler checks that it is not used after the `string` changes, moves or ends (the view rule, OS2155 to OS2158;
**Implemented**, native compiler): take the view again after the change, or keep a copy with `string(v)`.

```okayscript error=OS2155
string s = string("abc")
string_view v = s.AsStr()
s.Append("d")
print(v)
```

```text
main.okay:4:7: error OS2155: `v` looks into `s`, which was changed, moved or lent to be changed on line 3: a view cannot be used after its string changes (its bytes may have moved); take the view again, or keep a copy with string(v)
```

More cases: [Memory Management](Memory-Management#views-of-strings). Not checked yet (**Incomplete**): the same rule
for array slices (`T[]`).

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
| `Equals(string)`, `Hash()` | so a `string` can be a `Map` key; `a == b` on two strings calls Equals, and a `string` with a `string_view` (`s == "x"`, `view != s`, `s < "m"`) compares the bytes (design note 101) |
| `Clear()`, `Reserve(n)` | empties it; makes room for `n` bytes |

`text.ParseI64(s, ref out)` and `text.ParseF64(s, ref out)` (with `import okay.text`) turn text into numbers and
return `false` for text that is not a number. Full list: [Standard Library Reference](Standard-Library-Reference).

```okayscript run
import okay.text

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
function Find(int[4] items, int wanted) -> int? {
    foreach (i, v in items) {
        if (v == wanted) {
            return Optional<int>.Has(i as int)
        }
    }
    return Optional<int>.None
}

int[4] items = [5, 8, 13, 21]
match (Find(items, 13)) {
    Has(at) => print(at)
    None => print("not found")
}
match (Find(items, 4)) {
    Has(at) => print(at)
    None => print("not found")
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
(2026-12-05), and in the script VM (`okayscript script`) since 2026-12-10: `T?` variables, parameters, fields and
results, `None`, `Optional<T>.None` and `.Has(x)`, `??`, `?.`, `is None` and `is Has(v)`, and `match` (design note 138).
The VM finds a `T?` used where its item is wanted while running; the engine's game scripts read `None` as `null`.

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
    public long w
    public long h
    public function Area() -> long {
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

The same forms in a script file, run by the script VM:

```okayscript vm
function Half(long n) -> long? {
    if (n % 2 == 0) {
        return n / 2
    }
    return None
}

long? best = Half(10)
print(best)
print(Half(3) ?? -1)
if (best is Has(b) && b > 2) {
    print(b)
}
best = None
print(best is None)
```

```output
Has(5)
-1
5
true
```

## dynamic: values whose kind is known while running

Status: **Implemented** (since 2026-12-04; linux-x64, linux-arm64 in the project's simulator, windows-x64 through the
stand-ins; design note section 62).

A `dynamic` holds one of seven kinds of value, decided while the program runs: **null**, a **bool**, a **long**, a
**double**, a **string**, a **list** of dynamic values, or a **map** from string keys to dynamic values (the keys keep
the order they were added in). It is for data whose shape a file decides, such as JSON, dialogue or Visual Scripting
values. Everything else in a module keeps its fixed type.

- **Making one:** a `bool`, a whole number, a `float`/`double`, a `string_view` or a `string` goes where a `dynamic`
  is wanted and becomes one (`dynamic d = 5`, `list.Push("text")`, `x as dynamic`). A whole number becomes a long (an
  `unsigned long` too big for a long becomes the nearest double). `dynamic()` is null; `DynamicList()` and
  `DynamicMap()` are an empty list and map. A `char`, a struct or an enum does not become one (OS2002).
- **Reading it:** `d as long`, `d as int` (any whole number type), `d as double`, `d as float`, `d as bool`,
  `d as string_view` check the kind while running and panic when it is wrong (a double converts to a whole number only
  when it has no fraction; a number outside the type's range panics). `d.Kind()` gives a `DynamicKind`
  (`Null`, `Bool`, `Long`, `Double`, `Text`, `List`, `Map`), `d.KindName()` the same as a word, and `IsNull()`,
  `IsBool()`, `IsLong()`, `IsDouble()`, `IsNumber()`, `IsString()`, `IsList()`, `IsMap()` ask without panicking.
- **Lists and maps:** `d[i]` is item `i` of a list (any whole number type), `d["key"]` the value of a key of a map (a
  `string_view` or a `string`); both can be read and changed (`d[0] = 5`, `d["a"]["b"] += 1`). Writing a key the map
  does not have adds it; writing a key into a null makes it a map. Reading a missing key or an index out of range
  panics; `d.Has(key)` and `d.Count()` ask first. `Push`, `Pop`, `RemoveAt`, `Set`, `Remove`, `KeyAt`: see
  [Standard Library Reference](Standard-Library-Reference#okaydynamic).
- **foreach:** `foreach (v in d)` walks a list's items or a map's values in order; `foreach (i, v in d)` also gives
  the position `i` (an `unsigned long`; a map's key is `d.KeyAt(i)`). The dynamic being walked cannot be changed or
  moved inside the loop (OS2006, OS2057). Any other kind panics.
- **Operators:** `+ - * / %` and unary `-` on numbers: two longs give a long (overflow checked as for `long`), a double
  on either side gives a double; `+` also joins two strings. `==` and `!=` compare kind and contents (a long and a double
  are equal when they are the same number; maps with the same keys and values in any order are equal) and never panic.
  `< <= > >=` compare two numbers exactly by value, or two strings byte by byte. A plain value works on either side
  (`d + 1`, `1 + d`, `d == "yes"`). Any other mix panics.
- **Ownership:** a `dynamic` needs cleanup, so it moves like a `string` or a `List`; its memory is freed when its owner
  ends. An item cannot move out of its list or map (OS2058): `d["a"].Copy()` makes a new value with the same contents.
- **print and JSON:** `print(d)` writes its JSON text; `d.ToJson()` gives it as a `string`, and
  `ParseJson(text)` reads JSON text (it can fail: see below).

```okayscript run
module dyn

function main() {
    dynamic player = DynamicMap()
    player["name"] = "Ann"
    player["level"] = 3
    player["items"] = DynamicList()
    player["items"].Push("sword")
    player["items"].Push(2.5)
    player["level"] += 1
    print(player["name"] as string_view)
    int level = player["level"] as int
    print(level)
    print(player["items"].Count())
    foreach (i, item in player["items"]) {
        print(item.KindName())
    }
    print(player.Has("gold"))
    print(player["level"] == 4)
    print(player)
    dynamic sum = 7
    sum = sum + 0.5
    print(sum)
}
```

```output
Ann
4
2
string
double
false
true
{"name":"Ann","level":4,"items":["sword",2.5]}
7.5
```

A wrong kind is a panic, as an index out of range is:

```okayscript panic
module wrongkind

function main() {
    dynamic d = "four"
    print(d as long)
}
```

```text
panic: the dynamic value is a string, not the kind this needs
  at okay.dynamic.NotKind (okay/dynamic.okay:...)
  at okay.dynamic.dynamic.AsLong (okay/dynamic.okay:...)
  at main (wrongkind.okay:5:11)
```

### JSON text

`ParseJson(string_view text)` reads one JSON value (RFC 8259) and **throws a `JsonError`** when the text is not JSON,
so it needs `try` or `catch` ([Functions and Control Flow](Functions-and-Control-Flow#typed-errors-throws-try-catch)).
The error says the line, the column (counted in characters) and what was wrong; `DescribeJsonError(e)` makes the text.
Whole numbers that fit a `long` are read as longs, other numbers as the nearest double; `\u` escapes and UTF-16
surrogate pairs are decoded; the text must be UTF-8; a key may appear only once in an object; nesting deeper than 512
is refused. `ToJson()` writes one line with no spaces, the keys in their order, and every finite number so that it
reads back as exactly the same value (NaN and infinities, which JSON cannot hold, are written as `null`).

```okayscript run
module json

function Read(string_view text) {
    try {
        dynamic doc = try ParseJson(text)
        long total = 0
        foreach (n in doc["scores"]) {
            total += n as long
        }
        print(total)
        print(doc["name"] as string_view)
        print(doc.ToJson().AsStr())
    } catch (JsonError e) {
        print(DescribeJsonError(e).AsStr())
    }
}

function main() {
    Read("{\"name\": \"caf\\u00e9\", \"scores\": [10, 20, 12], \"ratio\": 0.1}")
    Read("{\"name\": \"x\",\n \"scores\": [1, 2,]}")
}
```

```output
42
café
{"name":"café","scores":[10,20,12],"ratio":0.1}
line 2, column 18: expected a value (an object, an array, a string, a number, true, false or null)
```

**In scripts:** `okayscript script` has `dynamic` too since 2026-12-12 (design note 236): the same kinds, `as`, `[ ]`,
operators, `foreach`, methods, `print` and `ParseJson` with the same lines, columns and messages, and a map keeps the
order its keys were added in. Since design note 241 it checks a dynamic's ownership as natively: one walked by a
`foreach` is not changed (OS2006) or moved (OS2057) inside the loop, an item or a field is not moved out (OS2058;
`.Copy()` makes a new one), text before a dynamic in an order comparison is refused (`"a" < d`, OS2012), `"x" + d` is a
dynamic, and a `List<dynamic>`'s items and a `Map<K, dynamic>`'s values are dynamics.

Not done yet: `d.name` for `d["name"]`; `foreach` giving a map's keys directly; pretty-printed JSON (design note 62.3).

## Vectors (SIMD)

Status: **Experimental** (checked on Linux x86-64, in our ARM64 simulator and through the Windows stand-ins; not yet
run on real ARM64 or Windows machines; design note section 61).

Ten built-in 16-byte vector types do one operation on every lane at once: `f32x4` (four `float` lanes), `f64x2`,
`i8x16`, `u8x16`, `i16x8`, `u16x8`, `i32x4`, `u32x4`, `i64x2` and `u64x2` (the lane type, then how many). The `i` and `u`
lanes are `signed char`, `short`, `int`, `long` and their `unsigned` kinds. On x86-64 they are SSE2 registers (every
x86-64 processor has SSE2); on ARM64, NEON.

- **Making one:** `f32x4()` (all zero), `f32x4(x)` (every lane `x`), `f32x4(a, b, c, d)` (one value per lane),
  `f32x4.Load(arrayOrSlice, i)` (lanes from elements `i` to `i + 3`), `i32x4.FromBits(v)` (the same 16 bytes read as
  another vector type). A vector made only of constants can be a module variable.
- **Storing:** `v.Store(arrayOrSlice, i)`. `Load` and `Store` check the bounds and panic outside them.
- **Operators:** `+ - *` on every type, `/` on float lanes, `& | ^` on integer lanes, `<<` and `>>` by a whole number
  (checked: at most the lane size minus one), unary `-`, and `~` on integer lanes (every bit turned around, the same
  as `Not()`; design note 112). `==` and `!=` compare whole vectors and give a `bool`.
- **Lanes:** `v[i]` reads or writes one lane.
- **Masks:** `a.Equal(b)`, `NotEqual`, `Less`, `LessOrEqual`, `Greater`, `GreaterOrEqual` give a vector of integer
  lanes of the same size, all ones where it holds; `mask.Select(x, y)` takes `x`'s lane where the mask is set and `y`'s
  elsewhere; `mask.Any()`, `mask.All()`, `mask.Not()`, `mask.AndNot(other)`.
- **Maths:** `Min`, `Max`, `Abs`, `Sqrt` (float lanes), `Sum` (all lanes added).
- **Lane order:** `v.Shuffle(3, 2, 1, 0)` (constant lane numbers), `a.ShuffleWith(b, 0, 1, 4, 5)` (lanes 4 and up come
  from `b`).
- **Conversions:** `ToF32x4`, `ToI32x4`, `ToF64x2`, `ToI64x2`; float to integer truncates toward zero and saturates,
  as `as` does.

```okayscript run
module vectors

function main() {
    f32x4 a = f32x4(1.0, 2.0, 3.0, 4.0)
    f32x4 b = f32x4(4.0, 3.0, 2.0, 1.0)
    f32x4 c = a * b + f32x4(0.5)
    print(c[0])
    print(c[1])
    print(c.Sum())
    f32x4 low = a.Less(b).Select(a, b)
    print(low[2])
    print(a.Less(b).Any())
    print(a.Less(b).All())
    float[8] data = [1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0]
    f32x4 total = f32x4.Load(data, 0) + f32x4.Load(data, 4)
    print(total.Sum())
    i32x4 n = (a * f32x4(2.5)).ToI32x4()
    print(n[3])
}
```

```output
4.5
6.5
22.0
2.0
true
false
36.0
10
```

Not done yet: conversions between `unsigned long` lanes and floats, from floats to `unsigned int`/`unsigned long` lanes and between `f32x4` and
`f64x2`; array literals as vector values; SSE4.1 and AVX (only SSE2 is used, so the
code runs on every x86-64 processor). Some operations SSE2 lacks (8-bit and 64-bit multiplies, 64-bit compares,
min and max) go one lane at a time on x86-64 and are slower there.

## Type aliases

Status: **Implemented** in the native compiler (design note 116, 2026-12-09) and in the script VM (`okayscript script`,
design note 150, 2026-12-10). The VM swaps each use of an alias for the type it names before it reads the file, so the
same aliases work and the same mistakes are refused, at the same line, on both sides. The VM cannot use an alias of a
type it does not have itself (a function type, `T?`).

`type Name = Existing` gives a type another name. It goes in the module, outside functions, and may be `public`. The
alias **is** the type it names, not a new one: values pass between the two with no conversion, and the alias has
everything the type has (its struct literal, constructor, enum cases, methods, `extend`). Error messages show the
type's own name. An alias may be used before the line that declares it.

With type parameters, an alias names a family of types: `type Many<T> = c.List<T>` makes `Many<int>` the type
`c.List<int>`. The parameters take no constraints (the type the alias names checks them).

```okayscript run
import okay.collections as c

struct Vec2 {
    public int x
    public int y
}

type Id = unsigned long
type Point = Vec2
type Handler = (int) => int
type Row = int[3]
type Many<T> = c.List<T>

function Next(unsigned long n) -> Id {
    return n + 1
}

function Twice(int v) -> int {
    return v * 2
}

Id a = Next(40)
unsigned long plain = a            // the same type: no `as`
print(plain)

Point p = Point { x = 3, y = 4 }   // the struct literal under the alias's name
Vec2 q = p
print(q.x + q.y)

Handler h = Twice
print(h(21))

Row r = [1, 2, 3]
print(r[2])

Many<Id> ids = Many<Id>()
ids.Push(a)
print(ids.Length())
```

```output
41
7
42
3
1
```

An alias that names itself, straight or through other aliases, is OS2261; so is an alias with the name of a type of
the language (`type int = long`), and one written inside a function. Two declarations of one name in a module are
OS2004. Using another module's alias needs `public` there (OS2030).

```okayscript error=OS2261
module cycle

type A = B
type B = A

function main() {
    A x = 1
}
```

```text
cycle.okay:4:10: error OS2261: the type alias `A` names itself (A -> B -> A): an alias is another name for a type that exists without it
    type B = A
             ^
```

Not there: an alias that makes a new, separate type (a `Meters` that does not mix with `Feet`); use a struct with
one field for that.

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
while compiling. `AlignOf<T>()` (2026-12-10, design note 150) gives its alignment: the number of bytes its address is
always a multiple of (a whole number or float is aligned to its size, a struct to its largest field, or more with
`@align(n)`, an array to its item). Both are constants, so either may be an array size directly. The script VM has
neither (it does not lay values out in memory).

```okayscript run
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

```okayscript run
struct Mixed {
    public unsigned char tag
    public double value
}

print(AlignOf<Mixed>())          // its largest field is a double
print(SizeOf<Mixed>())           // 1, then 7 bytes of padding, then 8
unsigned char[SizeOf<Mixed>() * 2] bytes
print(bytes.length)
```

```output
8
16
32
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
  (OS2004). There is no shadowing. `okayscript script` checks the same since 2026-12-10, before the script runs.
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
`okayscript script` checks the same since 2026-12-10 (design note 145), before the script runs; a `long? x` with no value
is not None there either: it must be set before it is read.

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

`const NAME = value` and `const T NAME = value`, at module level or inside a function. A constant is a whole number,
a float, a `bool`, a `char` or (2026-12-10, design note 150) a `string_view`. The value is worked out while
compiling: literals, other constants, arithmetic, `SizeOf<T>()`, `AlignOf<T>()`, and (round E3, module level) a call of the program's
functions, run while compiling as a module variable's starting value is ([below](#starting-values-computed-while-compiling)):
`const long K = Table(5)` is a constant like any other, so it can be an array size. A constant cannot be assigned
(OS2022) or lent with `ref` (OS2022), and a name cannot hide a module constant (OS2004).

- Without a type, a constant acts like a literal: `const N = 4` takes the type it is used as (so it can be an array
  size and a `long` and an `unsigned char` in different places).
- With a type, it has that type and must fit (OS2003).
- A constant worked out from itself is OS2020; a value that is not known while compiling is OS2020.
- Array sizes and `case` values must be constants.

```okayscript run
const N = 3
const long KB = 1 << 10
const LIMIT = N * 100

int[N] cells = [1, 2, 3]
print(cells[N - 1])
print(KB * 4)
unsigned short limit = LIMIT
print(limit)
```

```output
3
4096
300
```

A text constant, `const string_view NAME = "text"` (or `const NAME = "text"`), is a literal or another text constant;
each use reads as the literal itself, so it works wherever a literal does (a module variable's starting value, a call
run while compiling, another module through `public`). It is not a number, so it is no array size (OS2020), and a
call or a variable is not known while compiling (OS2020). `const string` is OS2002: a `string` owns its text, and a
constant owns nothing. Text constants work the same way in the script VM.

```okayscript run
const string_view TITLE = "Okay Quest"
const GREETING = "hello"

function Rank() -> string_view {
    const string_view R = "Captain"
    return R
}

print(TITLE)
print(GREETING)
print(Rank())
print(TITLE.Length())
```

```output
Okay Quest
hello
Captain
10
```

### Constant arrays

Status: **Implemented** (2026-12-06, design note 82), native compiler, linux-x64, linux-arm64 and windows-x64; inside
functions since 2026-12-10 (design note 155); in the script VM (`okayscript script`) since 2026-12-10 too, the same
refusals at the same line; not in the engine's game scripts.

`const T[N] NAME = value` and `const T[] NAME = [a, b, c]` declare, in the module or inside a function, an array the program only reads: a
lookup table, a list of names, a CRC table. With `T[]` the length is the number of items in the literal; with `T[N]`
the value may be a literal or a call run while compiling ([below](#starting-values-computed-while-compiling)). The
items are numbers, `bool`, `char`, `string_view` or structs of them, as for a module variable's starting value.

- Read it: `NAME[i]` (checked against the length like any array), `NAME.length`, `foreach (x in NAME)`, and as a
  value: `var t = NAME` makes a copy that can change. `public const` makes it readable from other modules
  (`tables.NAMES[2]`).
- Lent as a **read-only slice**: a parameter written `const T[] xs` takes it, and `NAME[a..b]` is a `const T[]`
  (2026-12-12, design note 210; [Arrays and Collections](Arrays-and-Collections#read-only-slices-const-t)). Threads may
  read a constant array at once (the race check, OS2084, leaves it out: nothing changes it).
- Not allowed (OS2022, "is a constant array"): changing an item (`=`, `+=`, `++`), assigning the whole array, `ref` to
  an item, `&NAME[i]`, and lending it where a plain slice `T[]` is wanted (a plain slice can change its items). Copy it
  into a variable first.
- `const T[] NAME = []` and `const T[] NAME = F()` are OS2020 (the length comes from a literal with at least one item;
  write `T[N]` for a call).
- Inside a function (2026-12-10, design note 155) it is the same module data, seen from its declaration to the end of
  its block; its value may use constants, literals and calls, not a variable of the function (OS2020), and a block
  declares a name once (OS2004). Before, it was OS2011.
- The script VM refuses the same changes (OS2022) while reading the file, makes `var t = NAME` a copy, and refuses a
  constant whose value reads a variable (OS2112 at the top level, OS2020 in a function) or is a list, map or object
  (OS2002). Its other arrays are still shared where natively they are copied.

```okayscript run
const int[] kPrimes = [2, 3, 5, 7, 11]
const string_view[3] kNames = ["red", "green", "blue"]

long sum = 0
foreach (p in kPrimes) {
    sum += p
}
print(sum)
print(kPrimes.length)
print(kNames[1])
var copy = kPrimes
copy[0] = 1
print(copy[0] + kPrimes[0])
```

```output
28
5
green
3
```

```okayscript error=OS2022
const int[] kTable = [1, 2, 3]

kTable[0] = 9
```

```okayscript run
function Digit(int i) -> char {
    const char[] kHex = ['0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f']
    return kHex[i]
}

print(Digit(11))
```

```output
b
```

### Checks while compiling: const assert

Status: **Implemented** in the native compiler (design note 116, 2026-12-09) and the script VM (design note 155,
2026-12-10).

`const assert(condition, "message")` is checked while the program is compiled. When the condition is false the
compile stops with OS2262 and the message; when it is true nothing of it is left in the program. The condition is a
`bool` known while compiling: constants, `SizeOf<T>()`, and calls of functions the compiler can run itself (the same
ones a constant's value may call). The message is a text in quotes and may be left out.

It may stand in the module (beside the constants and types it checks), in a function, and in a generic function or a
method of a generic struct, where it is checked for every type the generic is used with.

```okayscript run
struct Header {
    public unsigned int magic
    public unsigned short version
    public unsigned short flags
}

const int LIMIT = 64

const assert(SizeOf<Header>() == 8, "Header is 8 bytes in the file format")
const assert(IsPowerOfTwo(LIMIT), "LIMIT must be a power of two")

function IsPowerOfTwo(int n) -> bool {
    return n > 0 && (n & (n - 1)) == 0
}

// any type of at most one machine word
function Small<T>(T v) -> T {
    const assert(SizeOf<T>() <= 8, "Small takes values of at most 8 bytes")
    return v
}

print(Small(5))
print(Small(2.5))
```

```output
5
2.5
```

```okayscript error=OS2262
module sizes

struct Big {
    public long a
    public long b
}

function Small<T>(T v) -> T {
    const assert(SizeOf<T>() <= 8, "Small takes values of at most 8 bytes")
    return v
}

function main() {
    Big b = Big { a = 1, b = 2 }
    Big c = Small(b)
    print(c.a)
}
```

```text
sizes.okay:9:18: error OS2262: const assert failed: Small takes values of at most 8 bytes (in Small<Big>)
        const assert(SizeOf<T>() <= 8, "Small takes values of at most 8 bytes")
                     ^
```

A condition that reads a variable is OS2262 too ("`n` is a variable"): for a check when the program runs, write
`if` and `panic`. A condition that is not a `bool` is OS2012. In a generic function with constraints, the body is
also checked once without real types; a `const assert` is only worked out for real ones.

The script VM (`okayscript script`) has no compile step: it makes every check that reads only constants, literals
and calls before the program's statements run (after its top-level constants), so a failing one stops the program
before it prints anything, with the same message at the same line; one in a function that reads a constant of that
function, or in a generic function, is made where it stands, when it runs. `SizeOf` is not in the VM. A panic
inside a check is a panic there (natively OS2020).

```okayscript vm
const int LIMIT = 64

function IsPowerOfTwo(int n) -> bool {
    return n > 0 && (n & (n - 1)) == 0
}

const assert(LIMIT % 8 == 0, "LIMIT must be a multiple of 8")
const assert(IsPowerOfTwo(LIMIT), "LIMIT must be a power of two")
print(LIMIT / 8)
```

```output
8
```

## Module variables

Status: **Implemented**.

A variable declared outside any function **in a module file** (one that starts with `module name`) belongs to the
module and lives as long as the program. In a program file (no `module` line) a variable written at the top level is
a local of the program's top-level code instead: any type works and it is cleaned up at the end, but functions cannot
use it (OS2112); see [Language Reference](Language-Reference#program-files). So the example below, whose functions
change module variables, stays a module file with `function main()`.

- `T name = value`, `T name` (starts as zero), or `var name = value`. The starting value must be known while compiling
  (OS2020): a constant expression, or a whole call of a function of the program, which the compiler runs while
  compiling (below).
- A module variable may be up to 1 GiB. One over 1 MiB lives in memory the program maps when it starts, so the program
  file stays small; it starts as zeros and takes no starting value, and cannot be `threadlocal` or hold values that
  need cleanup (OS2021). Locals, parameters and results stay at most 1 MiB (they live on the stack): use a module
  variable, a `List`, or lend the array with `ref`.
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

### Starting values computed while compiling

Status: **Implemented** on all three targets.

A module variable's starting value may be a call of a function of the program. The compiler runs the function while
compiling and puts the result in the program's data, so nothing runs when the program starts. Tables (CRC, sine,
lookup tables of a file format) are made this way.

```okayscript run
module tables

function MakeCrcTable() -> unsigned int[256] {
    unsigned int[256] t
    for (unsigned int n = 0; n < 256; n++) {
        unsigned int c = n
        for (int k = 0; k < 8; k++) {
            if ((c & 1) != 0) {
                c = 0xEDB88320 ^ (c >> 1)
            } else {
                c = c >> 1
            }
        }
        t[n] = c
    }
    return t
}

unsigned int[256] crcTable = MakeCrcTable()

function main() {
    print(crcTable[1])
    print(crcTable[255])
}
```

```output
1996959894
755167117
```

Round E3: a constant from a call, with a `List` and `match` inside it.

```okayscript run
enum Op { Add, Mul }

function Apply(Op op, long a, long b) -> long {
    return match (op) {
        Add => a + b
        Mul => a * b
    }
}
function SumOfSquares(long n) -> long {
    List<long> l = List<long>()
    for (long i = 1; i <= n; i++) {
        l.Push(Apply(Op.Mul, i, i))
    }
    long t = 0
    for (unsigned long i = 0; i < l.Length(); i++) {
        t += l[i]
    }
    return t
}

const long K = SumOfSquares(10)
int[K] cells
print(K)
print(cells.length)
```

```output
385
385
```

While compiling, the function may use locals, parameters, arrays, structs, loops, `switch`, other functions of the
program (also recursive, up to 1,000 calls deep) and constants; since round E3 also methods (`this` read or `ref`),
`match` (statement and value), `if` as a value, enums with values and `T?` (`??`, `is`), `ref` results, and a `List`
or a `string` inside the call (okay.mem's memory is a table of blocks while compiling: every read and write is checked
against its block, at most 256 MiB). The checks of a debug build apply. These are refused with OS2020, at the place
they happen (a mistake inside the library is shown at the call in the program's code, with the library's place after
the message): reading another module variable, functions that throw, lambdas, interface values, classes, the OS
(printing, files), a panic (the message is the one the program would print), more than 20,000,000 steps, and a result
that holds memory made while compiling (a text, a pointer, a List: the program's data cannot point at it). The
okay.math built-ins `math.Sqrt` and `math.Floor` run too (2026-12-10, design note 152; the rest of okay.math is
OkayScript code and always did), with the same bits as the compiled code. A module variable's starting value is
one whole call (`five() + 1` is OS2020 there); a `const` may be any value made of calls, constants and literals
(`const long K = Five() + 1`, `const double HALF = math.Sqrt(2.0) / 2.0`; 2026-12-10).

```okayscript run
import okay.math

const double HALF_ROOT2 = math.Sqrt(2.0) / 2.0
const long STEPS = math.Floor(10.0 / 3.0) as long + 1
long[STEPS] slots
print(HALF_ROOT2)
print(slots.length)
```

```output
0.7071067811865476
4
```

```okayscript error=OS2020
module forever

function Spin() -> long {
    long n = 0
    while (true) {
        n += 1
    }
    return n
}

long value = Spin()

function main() {
    print(value)
}
```

## Type inference with var

Status: **Implemented**.

`var x = e` gives `x` the type of `e`. A whole-number literal alone gives `int`, a float literal `double`, a character
literal `char`, a string literal `string_view`, `true`/`false` `bool`. Write the type when you want another one
(`long total = 0`, `unsigned char b = 7`). `var` needs a value: `var x` alone is OS1002.

```okayscript run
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
`okayscript/okay/dynamic.okay` (`dynamic`, JSON),
`okayscript/native/tests/run/` (`ints_*`, `float_*`, `char_*`, `str_*`, `string_basic`, `widening`, `casts`,
`release_wrap`, `dynamic_*`), `okayscript/native/tests/panic/`, `okayscript/native/tests/bad/`, and
`docs/scripting/okayscript_systems_design.md` sections 15.3, 16, 19, 22 and 62.
