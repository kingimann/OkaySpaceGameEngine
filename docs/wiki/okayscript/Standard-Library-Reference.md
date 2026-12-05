# Standard Library Reference

This page lists every public type, function, method and constant of the OkayScript standard library for compiled
module files: the files in `okayscript/okay/` (`core`, `mem`, `collections`, `text`, `math`, `os`, `fs`, `sync`,
`thread`, `os/cmdline`, and the per-system layer `os/linux` and `os/windows`), plus the compiler's built-in functions
and the low-level module `okay.arch.linux_x64`. For each it gives the signature, what it does, how it fails (an error
value you must handle, or a panic that stops the program), and on which targets it works. Examples are compiled and
run by the wiki checker.

The standard library is written in OkayScript itself and compiled into every program from source; it needs no C
library. The list was made from the source files (every line that starts with `public`), so nothing is left out; the
`Sources` section at the end says where each part lives.

## Contents

- [How to read this page](#how-to-read-this-page)
- [Built-in functions (compiler intrinsics)](#built-in-functions-compiler-intrinsics)
- [string_view methods](#string_view-methods)
- [okay.core (prelude)](#okaycore-prelude)
- [okay.mem (prelude)](#okaymem-prelude)
- [okay.dylib](#okaydylib)
- [okay.collections (prelude)](#okaycollections-prelude)
- [okay.text (prelude)](#okaytext-prelude)
- [okay.dynamic](#okaydynamic)
- [okay.math](#okaymath)
- [okay.os](#okayos)
- [okay.fs](#okayfs)
- [okay.sync](#okaysync)
- [okay.thread](#okaythread)
- [okay.os.cmdline](#okayoscmdline)
- [okay.os.layer (internal)](#okayoslayer-internal)
- [okay.arch.linux_x64 (low level)](#okayarchlinux_x64-low-level)
- [Not in the library](#not-in-the-library)
- [Names kept for now](#names-kept-for-now)
- [Sources](#sources)

## How to read this page

- **Prelude** modules (`okay.core`, `okay.mem`, `okay.collections`, `okay.text`) are part of every program: their public
  names work without an `import` (`print`, `List`, `string`, `LiveBlocks`). `okay.dynamic` joins them in every program
  that writes the type word `dynamic` (and only then). They can also be imported to use the module
  name (`import okay.mem` then `mem.LiveObjects()`).
- Other modules need `import okay.math` (and so on); their names are then written `math.Sqrt`, `fs.ReadAll`. `import
  okay.os.cmdline as cl` gives a module a shorter name.
- **Module names.** Every library module is `okay.<name>`, in the folder `okayscript/okay/` (owner, 2026-12-05:
  "instead of std.core can we do okay.core, i dont want to use std"). The old names `std.<name>` are gone, with no
  alias: `import std.math` is refused with OS2102, at the module name, saying ``write `import okay.math` ``
  ([Common Errors](Common-Errors-and-Solutions#os2102-a-library-module-under-its-old-std-name)).
- **Targets.** Unless a row says otherwise, a function is **Implemented on all three targets**: linux-x64,
  linux-arm64 and windows-x64. How each was run: linux-x64 natively here; linux-arm64 in the project's own ARM64
  simulator; windows-x64 with Linux stand-ins of the kernel32 functions (the same machine code, the Windows calls
  replaced). Real Windows and real ARM64 Linux runs are done by the `okaycodegen-run` GitHub workflow; results there
  are reported in the design note, not checked by this page.
- **`throws os.IoError`** means the call can fail with an error value: write `try` before it to pass the error on, or
  `catch` to handle it (see [Functions and Control Flow](Functions-and-Control-Flow)). Ignoring it is refused (OS2090).
- **Panics** stop the program with a message and a stack trace and exit code 70 (see
  [Memory Management](Memory-Management#what-panics)).
- **Internal** names are public only so that other standard-library modules or the compiler can call them; do not call
  them from your own code. They are listed so the list is complete.

## Built-in functions (compiler intrinsics)

These are handled by the compiler itself; they are not in any `.okay` file. **Implemented** on all three targets.

| Function | What it does | Errors and panics |
|---|---|---|
| `print(x)` | writes `x` and a newline to standard output. `x` is a whole number, a float (the shortest text that reads back as the same value), a `char`, a `bool` (`true`/`false`) or a `string_view`. `print()` writes only a newline. A `string` is printed with `print(s.AsStr())`. | anything else is OS2002 |
| `panic("message")` | stops the program: `panic: message` and a stack trace on standard error, exit code 70. Takes a `string_view` literal only (OS2002). A function may end with it instead of `return`. | always panics |
| `SizeOf<T>()` | the size of `T` in bytes (an `unsigned long` constant) | |
| `NeedsCleanup<T>()` | `true` when `T` needs cleanup (a `bool` constant) | |
| `Hash(x)` | an `unsigned long` hash of a whole number, `bool`, `char`, plain enum or `string_view` (okay.collections' `HashU64` / `HashStr`), or `x.Hash()` for a struct | OS2002 for other types |
| `Equal(a, b)` | `a == b`, or `a.Equals(b)` for a struct | |
| `CheckIndex(unsigned long i, unsigned long n)` | panics with `index out of bounds (index i, length n)` unless `i < n` | panic |
| `CleanupAt(p)` | **unsafe**: runs the cleanup of the value `p` points at | OS2009 outside `unsafe` |
| `CleanupAndFree(p, size)` | **unsafe**: `CleanupAt(p)`, then `Free` of its block (how `Box` ends) | OS2009 outside `unsafe` |
| `math.Sqrt(x)` | square root of a `float` or `double`, correctly rounded (one CPU instruction) | OS2002 for an integer |
| `math.Floor(x)` | the largest whole number not above `x` (`float` or `double`; -0.0, NaN and infinities are returned unchanged) | |
| `math.WrappingAdd`, `math.WrappingSub`, `math.WrappingMul` | **Removed** (round E1): the operators `a +% b`, `a -% b`, `a *% b` of the language do this (OS2109 names the operator) | OS2109 |

The two `math.` intrinsics need `import okay.math`.

```okayscript run
import okay.math

struct Pair {
    int a
    long b
}

print(42)
print(-7)
print(2.5)
print(0.1 + 0.2)
print('é')
print(true)
print("text")
print()
print(SizeOf<Pair>())
print(NeedsCleanup<List<int>>())
print(math.Sqrt(2.0))
print(math.Floor(-2.5))
unsigned char x = 250
print(x +% 10)
print(4000000000 as unsigned long *% 5000000000)
```

```output
42
-7
2.5
0.30000000000000004
é
true
text

16
true
1.4142135623730951
-3.0
4
1553255926290448384
```

## string_view methods

A `string_view` is read-only UTF-8 text (a pointer and a byte count). **Implemented** on all three targets.

| Member | What it does |
|---|---|
| `s.length`, `s.Length()` | the number of bytes (`unsigned long`) |
| `s[i]` | the byte at `i` (`unsigned char`); panic past the end |
| `s[a..b]`, `s[a..]`, `s[..b]` | a `string_view` of bytes a to b; panics if the range is outside the text or cuts a UTF-8 character |
| `s.find(t)` | the byte offset of the first `t` in `s` (`long`), or -1; an empty `t` is found at 0 |
| `s.startsWith(t)`, `s.endsWith(t)` | `bool` |
| `s == t`, `s != t` | byte-for-byte equality |
| `s < t`, `s <= t`, `s > t`, `s >= t`, `s.Compare(t)` | order by bytes, which for UTF-8 is the order of the characters (code points); a text that is the start of a longer one comes first. `Compare` gives an `int` below 0, 0 or above 0 (round E2, **Implemented**; core.Ordered) |
| `foreach (c in s)` | each `char`, decoded from UTF-8 |
| `s.Data()` | the address of the first byte (`ptr<unsigned char>`), for `unsafe` code and C interop |

## okay.core (prelude)

File: `okayscript/okay/core.okay`. What `print` calls, number formatting, `Optional<T>`, and helpers the compiler uses.
Everything works on all three targets.

| Name | Signature | What it does |
|---|---|---|
| `Optional<T>` | `public enum Optional<T> { None, Has(T value) }` | a value that may be missing; written `T?`. See [Structures and Objects](Structures-and-Objects#optional-values). |
| `PrintI64` | `function PrintI64(long v)` | writes a signed number and a newline (what `print` calls) |
| `PrintU64` | `function PrintU64(unsigned long v)` | writes an unsigned number and a newline |
| `PrintF64` | `function PrintF64(double v)` | writes the shortest text that reads back as `v`, and a newline |
| `PrintF32` | `function PrintF32(float v)` | the same for a `float` |
| `PrintBool` | `function PrintBool(bool b)` | `true` or `false` and a newline |
| `PrintChar` | `function PrintChar(char ch)` | the character as UTF-8 and a newline |
| `PrintStr` | `function PrintStr(string_view s)` | the text and a newline, in one system call when the system takes it all |
| `PrintNewline` | `function PrintNewline()` | a newline |
| `WriteAll` | `unsafe function WriteAll(long fd, ptr<unsigned char> p, unsigned long len)` | writes `len` bytes to file descriptor `fd` (1 output, 2 error), repeating until all are out; stops silently on an error |
| `FormatF64` | `unsafe function FormatF64(double v, ptr<unsigned char> out) -> unsigned long` | writes the shortest text of `v` (without a newline) into `out` (room for 64 bytes); returns its length |
| `Utf8Encode` | `unsafe function Utf8Encode(unsigned int cp, ptr<unsigned char> out) -> unsigned long` | the UTF-8 bytes of a code point into `out`; returns how many (1 to 4) |
| `Utf8Decode` | `function Utf8Decode(ptr<unsigned char> p, unsigned long left, ptr<unsigned int> out) -> unsigned long` | decodes the character at `p` into `out`; returns its byte count. Invalid bytes give U+FFFD and count 1. |
| `StrEq`, `StrFind`, `StrStarts`, `StrEnds` | `function StrEq(string_view a, string_view b) -> bool` and so on | what `==`, `find`, `startsWith`, `endsWith` on `string_view` call |
| `StrCompare` | `function StrCompare(string_view a, string_view b) -> int` | what `<`, `<=`, `>`, `>=` and `Compare` on text call: below 0, 0 or above 0, by bytes |
| `Ordered` | `public interface Ordered { function Compare(this, Self other) -> int }` | the constraint of values that can be put in order (round E2): every number, `char`, `string_view` and `string`, and a struct that lists it with `Compare`; a constraint only, never the type of a value (OS2122). On numbers and `char`, `x.Compare(y)` is built in (a NaN gives 0) |
| `BigSet`, `BigMul`, `BigShl`, `BigMulPow10`, `BigCmp`, `BigAdd`, `BigSub`, `BigShr1`, `BigBitLength` | `unsafe`, on arrays of 32-bit limbs | **internal**: big-integer arithmetic for exact float printing and `ParseF64` |
| `PanicSite` | `function PanicSite(ptr<unsigned long> site, long a, long b, long c)` | **internal**: what a failed check calls to print its panic |
| `ClassLeakCheck` | `function ClassLeakCheck(ptr<unsigned long> sites)` | **internal**: the debug leak report at the end of `main` |

## okay.mem (prelude)

File: `okayscript/okay/mem.okay`. The heap allocator, `Box<T>`, and the live counts. All three targets (memory from
`mmap`/`munmap` on Linux, `VirtualAlloc`/`VirtualFree` on Windows). Details and examples:
[Memory Management](Memory-Management#the-heap-okaymem).

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Alloc` | `unsafe function Alloc(unsigned long size) -> ptr<unsigned char>` | `size` bytes (at least 1), 16-byte aligned, not cleared | panic `out of memory` |
| `Free` | `unsafe function Free(ptr<unsigned char> p, unsigned long size)` | gives back a block with the size it was made with; null does nothing | wrong use is undefined |
| `Realloc` | `unsafe function Realloc(ptr<unsigned char> p, unsigned long oldSize, unsigned long newSize) -> ptr<unsigned char>` | resizes: the same block when both sizes are in one size class, else a copy | panic `out of memory` |
| `CopyBytes` | `unsafe function CopyBytes(ptr<unsigned char> to, ptr<unsigned char> from, unsigned long n)` | copies `n` bytes (not overlapping) | |
| `MoveBytes` | `unsafe function MoveBytes(ptr<unsigned char> to, ptr<unsigned char> from, unsigned long n)` | copies `n` bytes (may overlap) | |
| `LiveBlocks` | `function LiveBlocks() -> long` | blocks handed out and not freed | |
| `LiveObjects` | `function LiveObjects() -> long` | class objects alive (debug builds; 0 in release builds) | |
| `ShareHeap` | `unsafe function ShareHeap()` | **internal**: called before the first thread starts; from then on the heap takes a lock | |
| `Box<T>` | `public struct Box<T>` | one `T` on the heap with one owner | |
| `Box<T>(value)` | `constructor(own T value)` | makes a Box holding `value` | panic `out of memory` |
| `Get` | `function Get(this) -> ref T` | the T, to read, inside one statement | |
| `At` | `function At(ref this) -> ref T` | the T, to change, inside one statement | |
| `Take` | `function Take(own this) -> T` | moves the T out; the Box ends | |
| `TableSlot` | `unsafe function TableSlot(ptr<unsigned char> object, unsigned long slot) -> ptr<unsigned char>` | slot `slot` of a COM-style object's table of methods (the object's first word points at the table); cast it to a C function pointer and call it with the object first | wrong use is undefined |

## okay.dylib

File: `okayscript/okay/dylib.okay`. Libraries loaded while the program runs: a DLL on Windows, a shared object (`.so`)
on Linux. **Where:** Windows programs and objects (kernel32's LoadLibraryW, GetProcAddress, FreeLibrary); Linux x64
and ARM64 **objects only** (`--emit obj`, through the C or C++ program's dlopen, dlsym, dlclose). A Linux program
OkayScript writes has no C library, so `import okay.dylib` there is refused (OS2040). Real Windows and ARM64 runs are
partly done: the `plugin` interop program runs on real Windows in CI (`okaycodegen-run`); ARM64 is checked with the
simulator only. Details: [Native Library
Interoperability](Native-Library-Interoperability#loading-libraries-while-running).

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Open` | `function Open(string_view path) -> Library throws LibraryError` | loads the library | `NotFound`, `NotALibrary`, `InvalidName`, `Failed` (also for a folder, on every system) |
| `Library.Symbol` | `function Symbol(this, string_view name) -> ptr<unsigned char> throws LibraryError` | the address of a function or variable | `NoSuchSymbol`, `InvalidName`, `Closed` |
| `Library.Close` | `function Close(ref this) throws LibraryError` | lets the library go (not done by itself at the end of scope: pointers taken from it would point at unloaded code) | `Closed`, `Failed` |
| `Library.IsOpen` | `function IsOpen(this) -> bool` | whether it is loaded | |
| `ErrorText` | `function ErrorText(LibraryError e) -> string_view` | the error in words | |
| `LibraryError` | `NotFound`, `NotALibrary`, `NoSuchSymbol`, `InvalidName`, `Closed`, `Failed(string reason)` | why | |

## okay.collections (prelude)

File: `okayscript/okay/collections.okay`. `List<T>`, `Map<K, V>`, hashing and sorting. All three targets. Every member
with its panics and examples: [Arrays and Collections](Arrays-and-Collections).

| Name | Signature | What it does | Panics |
|---|---|---|---|
| `HashU64` | `function HashU64(unsigned long x) -> unsigned long` | mixes 64 bits (shifts, xors, two odd multiplications; a bijection) | |
| `HashStr` | `function HashStr(string_view s) -> unsigned long` | hashes the bytes of a `string_view` | |
| `List<T>` | `public struct List<T>` | growable array; `List<T>()` is empty | |
| `Length` | `function Length(this) -> unsigned long` | item count | |
| `Reserve` | `function Reserve(ref this, unsigned long need)` | room for at least `need` items | `out of memory` |
| `Push` | `function Push(ref this, own T value)` | adds at the end | `out of memory` |
| `Pop` | `function Pop(ref this) -> T` | takes the last item out | `Pop on an empty List` |
| `At` | `function At(ref this, unsigned long i) -> ref T` | item i to change; `list[i] = v` | `index out of bounds` |
| `Get` | `function Get(this, unsigned long i) -> ref T` | item i to read; `list[i]` | `index out of bounds` |
| `Insert` | `function Insert(ref this, unsigned long i, own T value)` | inserts at i (0 to Length()) | `index out of bounds` |
| `RemoveAt` | `function RemoveAt(ref this, unsigned long i) -> T` | takes item i out | `index out of bounds` |
| `Clear` | `function Clear(ref this)` | cleans up every item; keeps the room | |
| `Swap` | `function Swap(ref this, unsigned long i, unsigned long j)` | swaps two items | `index out of bounds` |
| `Sort` | `function Sort(ref this)` | ascending by `<` (introsort, not stable) | |
| `SortBy` | `function SortBy(ref this, (T, T) => bool before)` | in the order `before` gives (not stable) | |
| `Map<K, V>` | `public struct Map<K, V>` | hash table; `Map<K, V>()` is empty | |
| `Length` | `function Length(this) -> unsigned long` | key count | |
| `Has` | `function Has(this, K key) -> bool` | is the key there | |
| `Get` | `function Get(this, K key) -> ref V` | the value to read; `map[key]` | `the Map has no such key` |
| `At` | `function At(ref this, K key) -> ref V` | the value to change; `map[key] = v` (the key must be there) | `the Map has no such key` |
| `Set` | `function Set(ref this, own K key, own V value)` | adds or replaces | `out of memory` |
| `Remove` | `function Remove(ref this, K key) -> bool` | removes; `false` when missing | |
| `Slots` | `function Slots(this) -> unsigned long` | the slot count, to walk every entry | |
| `Filled` | `function Filled(this, unsigned long slot) -> bool` | does slot hold an entry | `index out of bounds` |
| `KeyAt` | `function KeyAt(this, unsigned long slot) -> ref K` | key in a filled slot | `this slot of the Map is empty` |
| `ValueAt` | `function ValueAt(ref this, unsigned long slot) -> ref V` | value in a filled slot | `this slot of the Map is empty` |

## okay.text (prelude)

File: `okayscript/okay/text.okay`. `string`, number parsing and UTF-16. All three targets. The struct is
`public struct string` (called `String` before 2026-12-04); a value is made with `string(...)` (`string s = string("a")`).

A `string` owns UTF-8 bytes on the heap and grows by doubling (at least 16 bytes). A `string_view` taken from it (`AsStr`, `Slice`) points into
its bytes and is good only while the `string` exists and is not changed; the compiler does not check that yet.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `string(s)` | `constructor(string_view s)` | a `string` holding a copy of `s` | `out of memory` |
| `Length` | `function Length(this) -> unsigned long` | the number of bytes | |
| `Reserve` | `function Reserve(ref this, unsigned long need)` | room for at least `need` bytes | |
| `Append` | `function Append(ref this, string_view s)` | adds text | |
| `Push` | `function Push(ref this, char c)` | adds one character as UTF-8 | |
| `PushByte` | `function PushByte(ref this, unsigned char b)` | adds one byte (may make the text invalid UTF-8) | |
| `AppendI64`, `AppendU64` | `function AppendI64(ref this, long v)` | adds a whole number in decimal | |
| `AppendF64` | `function AppendF64(ref this, double v)` | adds the shortest text that reads back as `v` (as `print` shows it) | |
| `AppendBytes` | `unsafe function AppendBytes(ref this, ptr<unsigned char> p, unsigned long n)` | adds `n` bytes from `p` | |
| `AppendUtf16` (method) | `unsafe function AppendUtf16(ref this, ptr<unsigned short> p, unsigned long n)` | adds `n` UTF-16 code units as UTF-8; a lone surrogate becomes U+FFFD | |
| `AsStr` | `function AsStr(this) -> string_view` | the text as a `string_view` (points into the `string`) | |
| `Slice` | `function Slice(this, unsigned long from, unsigned long to) -> string_view` | bytes `from..to` as a `string_view` | panic if outside the text |
| `Clear` | `function Clear(ref this)` | empties it; keeps the room | |
| `Equals` | `function Equals(this, string other) -> bool` | same bytes | |
| `Compare` | `function Compare(this, string other) -> int` | order by bytes (`StrCompare`); `string` is core.Ordered, so `<` `<=` `>` `>=` work on it and `List<string>.Sort()` sorts it (round E2) | |
| `Hash` | `function Hash(this) -> unsigned long` | `HashStr` of the bytes (so `Map<string, V>` works) | |
| `ParseI64` | `function ParseI64(string_view s, ref long out) -> bool` | an optional `+`/`-` and digits 0-9 into `out`; `false` (out unchanged) if not a number or it does not fit | |
| `ParseF64` | `function ParseF64(string_view s, ref double out) -> bool` | a decimal number (optional sign, digits, optional `.` and digits, optional `e`/`E` exponent) into `out`, correctly rounded (ties to even); `false` if not a number | |
| `ParseF64Status` | `function ParseF64Status(string_view s, ref double out) -> int` | `ParseF64` that says what it found: 0 in range, 1 not a number, 2 out of range (overflow to infinity, or a tiny inexact result) | |
| `AppendUtf16` (function) | `function AppendUtf16(ref List<unsigned short> out, string_view s) -> bool` | appends the UTF-16 units of `s` to `out`; `false` at the first invalid UTF-8 byte | |

`ParseI64` and `ParseF64` take the whole text: spaces, `0x` prefixes, `inf` and `nan` are not numbers; `.5` and `5.`
are.

```okayscript run
string s = string("x = ")
s.AppendI64(-12)
s.Append(", y = ")
s.AppendF64(0.1)
s.Push('!')
print(s.AsStr())
print(s.Length())
print(s.Slice(0, 1))

long n = 0
print(ParseI64("-9223372036854775808", ref n))
print(n)
print(ParseI64("12a", ref n))
print(ParseI64("9223372036854775808", ref n))
double f = 0.0
print(ParseF64("2.5e-3", ref f))
print(f)
print(ParseF64Status("1e400", ref f))
print(f)
print(ParseF64(" 1", ref f))
```

```output
x = -12, y = 0.1!
17
x
true
-9223372036854775808
false
false
true
0.0025
2
inf
false
```

## okay.dynamic

File: `okayscript/okay/dynamic.okay`. Since 2026-12-04 (design note section 62). All three targets. The module is part of
the prelude of every program that writes the word `dynamic` anywhere (no `import` needed); other programs never read it.
How the language uses the type (literals, `as`, `d[i]`, `d["key"]`, operators, `foreach`, `print`) is on
[Data Types and Variables](Data-Types-and-Variables#dynamic-values-whose-kind-is-known-while-running); this table lists
the names.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `dynamic` | `public struct dynamic` | null, a bool, a long, a double, a string, a list or a map (string keys, in the order added); 24 bytes; needs cleanup | |
| `dynamic()` | | null | |
| `DynamicList` | `function DynamicList() -> dynamic` | an empty list | |
| `DynamicMap` | `function DynamicMap() -> dynamic` | an empty map | |
| `FromBool`, `FromLong`, `FromUnsigned`, `FromDouble`, `FromText`, `FromString` | `function FromLong(long v) -> dynamic` ... `function FromString(own string s) -> dynamic` | what the compiler calls where a value goes to a dynamic; `FromUnsigned` gives the nearest double above the longs; `FromText` copies, `FromString` takes the string | |
| `DynamicKind` | `public enum DynamicKind { Null, Bool, Long, Double, Text, List, Map }` | what `Kind()` gives | |
| `Kind`, `KindName` | `function Kind(this) -> DynamicKind`, `function KindName(this) -> string_view` | the kind, as an enum case or as a word (`"null"`, `"long"`, `"map"`, ...) | |
| `IsNull`, `IsBool`, `IsLong`, `IsDouble`, `IsNumber`, `IsString`, `IsList`, `IsMap` | `function IsNull(this) -> bool` | whether it is that kind (`IsNumber`: a long or a double) | |
| `AsBool`, `AsLong`, `AsDouble`, `AsString` | `function AsLong(this) -> long` ... `function AsString(this) -> string_view` | the value inside (`d as long` calls `AsLong`); `AsLong` also takes a double with no fraction a long holds, `AsDouble` a long (the nearest double); `AsString` points into the value | panic for another kind |
| `AsWholeIn` | `function AsWholeIn(this, long lo, long hi) -> long` | `AsLong`, checked to lie from `lo` to `hi` (what `d as int` and the other integer types call) | panic outside |
| `Count` | `function Count(this) -> unsigned long` | the items of a list or the keys of a map | panic for another kind |
| `Push`, `Pop` | `function Push(ref this, own dynamic item)`, `function Pop(ref this) -> dynamic` | adds an item at the end of a list; takes the last one out | panic for another kind or an empty list |
| `RemoveAt` | `function RemoveAt(ref this, long i) -> dynamic` | takes item `i` out of a list | panic outside the list |
| `Get`, `At` | `function Get(this, long i) -> ref dynamic`, `function At(ref this, long i) -> ref dynamic` | `d[i]`: item `i` of a list, to read or to change | panic outside the list or for another kind |
| `GetKey`, `AtKey` | `function GetKey(this, string_view key) -> ref dynamic`, `function AtKey(ref this, string_view key) -> ref dynamic` | `d["key"]`: to read (panic when missing) or to change (a missing key is added as null; a null becomes an empty map first) | panic for another kind |
| `Has` | `function Has(this, string_view key) -> bool` | whether a map has the key (`false` for anything that is not a map) | |
| `Set` | `function Set(ref this, string_view key, own dynamic value)` | sets a key's value (added at the end when new) | panic for another kind |
| `Remove` | `function Remove(ref this, string_view key) -> bool` | removes a key and its value; `false` when there is none | panic for another kind |
| `KeyAt` | `function KeyAt(this, unsigned long i) -> string_view` | the key at position `i` of a map (the positions `foreach (i, v in d)` gives) | panic outside |
| `Copy` | `function Copy(this) -> dynamic` | a new value with the same contents, lists and maps copied all the way down | |
| `Equals`, `Compare`, `Plus`, `Minus`, `Times`, `Divide`, `Remainder`, `Negate` | | the operators `==`, `<` ..., `+`, `-`, `*`, `/`, `%` and unary `-` | panic for kinds they do not take |
| `LoopItems` | `unsafe function LoopItems(this) -> ptr<dynamic>` | internal: where `foreach` finds the items | panic for another kind |
| `ToJson` | `function ToJson(this) -> string` | the value as JSON text on one line, keys in order; NaN and infinities as `null` | |
| `AppendJson` | `function AppendJson(this, ref string out)` | the same text added to the end of `out` | |
| `ParseJson` | `function ParseJson(string_view text) -> dynamic throws JsonError` | reads one JSON value (RFC 8259): whole numbers that fit a long as longs, other numbers as the nearest double, `\u` escapes and surrogate pairs decoded, UTF-8 checked, a key at most once per object, nesting at most 512 deep | `JsonError` |
| `JsonError` | `public enum JsonError { Invalid(long line, long column, string_view reason) }` | where (line and column from 1; columns count characters) and what was wrong | |
| `DescribeJsonError` | `function DescribeJsonError(JsonError e) -> string` | `"line L, column C: reason"` | |
| `kJsonMaxDepth` | `public const long kJsonMaxDepth = 512` | the deepest nesting `ParseJson` reads | |
| `PrintDynamic` | `function PrintDynamic(dynamic d)` | internal: what `print(d)` calls (the JSON text and a newline) | |

```okayscript run
module main

function main() {
    try {
        dynamic config = try ParseJson("{\"title\": \"Okay\", \"size\": [1280, 720], \"vsync\": true, \"gamma\": 2.2}")
        print(config["size"][0] as int)
        print(config["vsync"] as bool)
        print(config["gamma"] as double)
        print(config.KeyAt(0))
        config["size"][1] = 800
        config.Remove("gamma")
        config.Set("fullscreen", false)
        print(config)
        dynamic copy = config.Copy()
        print(copy == config)
    } catch (JsonError e) {
        print(DescribeJsonError(e).AsStr())
    }
    dynamic bad = ParseJson("[1, 2") catch dynamic()
    print(bad.IsNull())
    print(LiveBlocks())
}
```

```output
1280
true
2.2
title
{"title":"Okay","size":[1280,800],"vsync":true,"fullscreen":false}
true
true
0
```

## okay.math

File: `okayscript/okay/math.okay`; `import okay.math`. Floating-point functions written in OkayScript from IEEE 754-2019
and ISO C Annex F (special values: NaN in gives NaN out, signed zeros kept, the special cases of `Pow` and `Atan2` as
C defines them). All three targets.

**Names** (round E2, 2026-12-05). Each function has one name for every type it means something for: it is a generic
function ([Language Reference: constraints](Language-Reference#built-in-constraints)), made for the type of its
arguments, so `math.Sin(x)` is the `float` version when `x` is a `float` and the `double` version when it is a
`double`. Each version is the same code as the separate function it replaced (the `float` ones compute in `double` and
round once; the old names are listed [below](#names-kept-for-now)). The constraint in the signature says which types:
`Floating` (`float`, `double`), `Number` (every integer type too) or `Ordered` (numbers, `char`, `string_view`,
`string`'s values as `string_view`, structs with `Compare`). The intrinsics `Sqrt` and `Floor` take either width
([above](#built-in-functions-compiler-intrinsics)), and so do `Bits` and `FromBits`. Status: **Implemented**.

**Accuracy** (measured against the C library of the build machine, glibc 2.39, on 1,000,000 inputs per function; the
table is in design note section 24.2): `Sqrt`, `Floor`, `Ceil`, `Trunc`, `Round`, `Fmod`, `Abs`, `Min`, `Max`,
`Clamp` and `CopySign` are exact. The others are within 1 ulp (one unit in the last place), most of them correctly
rounded in nearly every case. Results can differ from the C library's in the last bit; they are the same on every
target.

| Name | Signature | What it does |
|---|---|---|
| `Number`, `Integer`, `Floating` | `interface Number : Ordered {}`, `interface Integer : Number {}`, `interface Floating : Number {}` | the constraints the built-in number types meet (only they: a struct cannot list them, OS2125) |
| `PI`, `TAU`, `E` | `const PI = 3.141592653589793` (no type) | π, 2π, e; like a literal, each takes the type where it is used (`float pi = math.PI` is the `float` nearest π), `double` when nothing decides |
| `INF`, `NAN` | `const INF = 1.0 / 0.0` (no type) | positive infinity, a quiet NaN, in the type where they are used |
| `Bits`, `FromBits` | `math.Bits(double) -> unsigned long`, `math.Bits(float) -> unsigned int`; `FromBits` the other way | the IEEE 754 bits of a `double` or `float`, and back; the width follows the argument's type (an integer literal given to `FromBits` is an `unsigned long`) |
| `IsNan`, `IsInf`, `IsFinite` | `function IsNan<T: Floating>(T x) -> bool` | NaN? infinite? neither NaN nor infinite? |
| `Abs` | `function Abs<T: Number>(T x) -> T` | absolute value: on `float` and `double` it also clears the sign of -0 and NaN; on a whole number `-x` below zero (which panics on the smallest value in a debug build, as `-x` does); an unsigned value as it is |
| `CopySign` | `function CopySign<T: Floating>(T x, T s) -> T` | `x` with the sign of `s` |
| `Min`, `Max` | `function Min<T: Ordered>(T a, T b) -> T` | on `float` and `double` IEEE 754-2019 minimumNumber/maximumNumber: a NaN counts as missing, -0 is below +0; on the other types the smaller (larger) one, the first when neither is |
| `Clamp` | `function Clamp<T: Ordered>(T x, T lo, T hi) -> T` | `lo` when below, `hi` when above, else `x` (a NaN `x` stays NaN); `lo <= hi` is the caller's promise |
| `Trunc`, `Ceil` | `function Trunc<T: Floating>(T x) -> T` | round toward zero / up |
| `Round` | `function Round<T: Floating>(T x) -> T` | nearest whole number, halves away from zero (as C's `round`) |
| `Fmod` | `function Fmod<T: Floating>(T x, T y) -> T` | `x - n*y` with `n = trunc(x/y)`, exact; the result has `x`'s sign |
| `Hypot` | `function Hypot<T: Floating>(T x, T y) -> T` | `sqrt(x² + y²)` without overflow on the way; infinity if either is infinite |
| `Sin`, `Cos`, `Tan` | `function Sin<T: Floating>(T x) -> T` | radians; exact argument reduction for every size of `x` |
| `Asin`, `Acos`, `Atan` | `function Asin<T: Floating>(T x) -> T` | inverse functions; NaN outside [-1, 1] for Asin and Acos |
| `Atan2` | `function Atan2<T: Floating>(T y, T x) -> T` | the angle of (x, y) in (-π, π] |
| `Exp`, `Exp2` | `function Exp<T: Floating>(T x) -> T` | eˣ, 2ˣ |
| `Log`, `Log2`, `Log10` | `function Log<T: Floating>(T x) -> T` | natural, base-2, base-10 logarithm; -inf at 0, NaN below 0 |
| `Pow` | `function Pow<T: Floating>(T x, T y) -> T` | xʸ with every special case of ISO C Annex F.10.4.4 |

The type is worked out from the arguments as for any generic call: `math.Min(a, 2.0)` with a `float` `a` is the
`float` version; with only literals (`math.Sin(0.5)`) it is `double`, and `math.Sin<float>(0.5)` writes the type.
`Min`, `Max` and `Clamp` on `string` values are refused where they are made (OS2057: the result would move one of two
borrowed strings); call them on `string_view`s (`a.AsStr()`). Nothing in okay.math panics or throws, apart from `Abs`
on the smallest whole number in a debug build.

```okayscript run
import okay.math

print(math.Sin(math.PI / 6.0))
print(math.Pow(2.0, 10.0))
print(math.Pow(-8.0, 1.0 / 3.0))
print(math.Log10(1000.0))
print(math.Atan2(1.0, -1.0))
print(math.Round(-2.5))
print(math.Fmod(-7.0, 3.0))
print(math.Min(math.NAN, 1.0))
print(math.IsNan(0.0 / 0.0))
print(math.Hypot(3.0, 4.0))
print(math.Sin(1.0 as float))
print(math.Bits(1.0))
float pi = math.PI
print(math.Bits(pi))
print(math.Abs(-7))
print(math.Max(3 as unsigned char, 200))
print(math.Clamp('q', 'a', 'f'))
print(math.Min("pear", "peach"))
```

```output
0.49999999999999994
1024.0
nan
3.0
2.356194490192345
-3.0
-1.0
1.0
true
5.0
0.84147096
4607182418800017408
1078530011
7
200
f
peach
```

## okay.os

File: `okayscript/okay/os.okay`; `import okay.os`. The process: arguments, environment, clocks, sleeping, exiting,
running other programs, the current folder, the CPU count, and the error type `IoError` that `okay.os` and `okay.fs`
use. All three targets; the work is done by `okay.os.layer` (one file per system).

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Args` | `function Args() -> List<string>` | the program's arguments: `[0]` the program as started, then each argument. Linux: the bytes the system gave. Windows: the command line split by Microsoft's rules. **Empty in an object** (`--emit obj`) on Linux. | |
| `Write` | `function Write(long fd, string_view text)` | writes all of `text` to descriptor `fd` (1 output, 2 error), no newline | errors are ignored |
| `Env` | `function Env(string_view name, ref string out) -> bool` | appends the value of environment variable `name` to `out`; `false` if not set. Names: exact on Linux, any case on Windows. | |
| `EnvList` | `function EnvList() -> List<string>` | every variable as `"NAME=value"` (Windows' hidden `=C:` entries left out) | |
| `MonotonicNs` | `function MonotonicNs() -> long` | nanoseconds on a clock that never goes back (for measuring time) | |
| `UnixTimeNs` | `function UnixTimeNs() -> long` | the wall clock: nanoseconds since 1970-01-01 00:00:00 UTC | |
| `SleepMs` | `function SleepMs(long ms)` | waits `ms` milliseconds (0 or less: returns at once) | |
| `Exit` | `function Exit(int code)` | ends the program now with `code` (0 to 255 on Linux). **Nothing is cleaned up** (no destructor runs, no leak report); output already written is kept (writes are not buffered). | |
| `Run` | `function Run(string_view program, List<string> args) -> long throws IoError` | runs a program, waits, returns its exit code (128 + the signal number if a signal ended it, Linux). A name without `/` is looked up in `PATH` (Linux); Windows searches as `CreateProcessW` documents and adds `.exe`. | `NotFound`, other IoErrors |
| `RunCapture` | `function RunCapture(string_view program, List<string> args, ref string output) -> long throws IoError` | like `Run`, and appends what the program writes to its standard output to `output` | same |
| `CurrentDir` | `function CurrentDir() -> string throws IoError` | the current folder, a full path | IoError |
| `CpuCount` | `function CpuCount() -> long` | how many CPUs this program may run on (at least 1) | |
| `CommandLine` | `function CommandLine(string_view program, List<string> args) -> string` | the Windows command line `Run` would use (quotes added as needed) | |
| `IoError` | `public enum IoError` | what went wrong (cases below) | |
| `ErrorText` | `function ErrorText(IoError e) -> string_view` | the error in words | |
| `ErrorFromNumber` | `function ErrorFromNumber(long number) -> IoError` | the IoError of a negative Linux error number | |
| `Checked` | `function Checked(long result) -> long throws IoError` | a layer result: the number when 0 or more, else its error | IoError |

`IoError` cases and their `ErrorText`: `NotFound` "no such file or folder", `NotAllowed` "permission denied",
`AlreadyExists` "already there", `NotAFolder` "not a folder", `IsAFolder` "a folder", `FolderNotEmpty` "folder not
empty", `InUse` "in use", `InvalidArgument` "invalid argument" (for example a path with a 0 byte), `NameTooLong` "name
too long", `NotOpen` "not an open file", `NotAProgram` "not a program that can be run", `OtherDrive` "on another drive
or file system", `NoSpace` "no space left", `OutOfMemory` "out of memory", `TooManyOpen` "too many open files",
`PipeClosed` "the other end of the pipe is closed", `DeviceFailed` "input/output error", and `Other(int number)`
"error" (any other Linux error number). Windows error codes are turned into these first.

```okayscript run
import okay.os

List<string> args = os.Args()
print(args.Length())
string dir = string("")
print(os.Env("OKAY_TEST_DIR", ref dir))
print(os.Env("SURELY_NOT_SET_12345", ref dir))
long t0 = os.MonotonicNs()
os.SleepMs(20)
long waited = os.MonotonicNs() - t0
print(waited >= 20000000)
print(os.UnixTimeNs() > 1700000000000000000)
print(os.CpuCount() >= 1)
string here = os.CurrentDir() catch string("?")
print(here.Length() > 0)
os.Write(1, "no newline, ")
os.Write(1, "then one\n")
print(os.ErrorText(os.IoError.NotFound))
```

```output
1
true
false
true
true
true
true
no newline, then one
no such file or folder
```

Running another program (`Run`, `RunCapture`) is shown as a compiled-only example, because the wiki checker does not
start other programs:

```okayscript check
module main
import okay.os

function main() {
    List<string> args = List<string>()
    args.Push(string("-n"))
    args.Push(string("hello"))
    string out = string("")
    try {
        long code = try os.RunCapture("echo", args, ref out)
        print(code)
        print(out.AsStr())
    } catch (os.IoError e) {
        print(os.ErrorText(e))
    }
}
```

## okay.fs

File: `okayscript/okay/fs.okay`; `import okay.fs` (and `import okay.os` to name `os.IoError`). Files and folders. All three
targets. Paths are UTF-8 text; `/` separates folders on every target and Windows also takes `\`; a relative path is
from the current folder.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `ReadAll` | `function ReadAll(string_view path) -> string throws os.IoError` | the whole file | `NotFound`, `IsAFolder`, ... |
| `WriteAll` | `function WriteAll(string_view path, string_view data) throws os.IoError` | writes `data` as the whole file (made if missing, emptied if there) | `NotFound` (missing folder), ... |
| `Append` | `function Append(string_view path, string_view data) throws os.IoError` | adds `data` at the end (made if missing) | IoError |
| `File` | `public struct File` | an open file; closed by `Close` or when it ends (its destructor) | |
| `Open` | `function Open(string_view path) -> File throws os.IoError` | opens to read | IoError |
| `Create` | `function Create(string_view path) -> File throws os.IoError` | opens to write; made if missing, emptied if there | IoError |
| `OpenAppend` | `function OpenAppend(string_view path) -> File throws os.IoError` | opens to add at the end; made if missing | IoError |
| `File.IsOpen` | `function IsOpen(this) -> bool` | is it open | |
| `File.Read` | `function Read(ref this, ref string out, unsigned long max) -> unsigned long throws os.IoError` | appends up to `max` bytes to `out`; returns how many (0 at the end) | `NotOpen` after Close |
| `File.Write` | `function Write(ref this, string_view data) throws os.IoError` | writes all of `data` | IoError |
| `File.Close` | `function Close(ref this) throws os.IoError` | closes now; closing a closed File does nothing | IoError |
| `File` constructor | `constructor()` | **internal**: a closed File (`fs.File()`); use `Open`, `Create`, `OpenAppend` | |
| `Info` | `struct Info { long size; bool isDir; long modifiedNs }` | what a path is: size in bytes, folder or not, last change (ns since 1970 UTC) | |
| `Stat` | `function Stat(string_view path) -> Info throws os.IoError` | the Info of `path` (follows symbolic links) | `NotFound` |
| `Exists` | `function Exists(string_view path) -> bool` | is there a file or folder | |
| `IsDir` | `function IsDir(string_view path) -> bool` | is there a folder | |
| `MakeDir` | `function MakeDir(string_view path) throws os.IoError` | makes one folder; its parent must exist | `NotFound`, `AlreadyExists` |
| `MakeDirs` | `function MakeDirs(string_view path) throws os.IoError` | makes the folder and every missing parent; an existing folder is fine | IoError |
| `Remove` | `function Remove(string_view path) throws os.IoError` | removes a file, or an empty folder | `FolderNotEmpty`, `NotFound` |
| `RemoveAll` | `function RemoveAll(string_view path) throws os.IoError` | removes a file or a folder with everything in it (stops at the first error) | IoError |
| `Rename` | `function Rename(string_view from, string_view to) throws os.IoError` | renames; a file already called `to` is replaced | `OtherDrive`, ... |
| `ListDir` | `function ListDir(string_view path) -> List<string> throws os.IoError` | the names in a folder (not `.` and `..`), sorted by their bytes | `NotAFolder`, `NotFound` |
| `IsSeparator` | `function IsSeparator(unsigned char c) -> bool` | `/`, and on Windows also `\` | |
| `Join` | `function Join(string_view a, string_view b) -> string` | `a` and `b` with one `/` between; `b` alone when `a` is empty | |
| `FileName` | `function FileName(string_view path) -> string_view` | the last name: `"c.txt"` of `"a/b/c.txt"`, `"b"` of `"a/b/"` | |
| `Parent` | `function Parent(string_view path) -> string_view` | the folder part: `"a/b"` of `"a/b/c.txt"`, `""` of `"c.txt"`, `"/"` of `"/c"` | |
| `Extension` | `function Extension(string_view path) -> string_view` | the last name's extension with its dot: `".gz"` of `"a.tar.gz"`, `""` of `".profile"` | |

`Join`, `FileName`, `Parent` and `Extension` only look at the text; they do not touch the disk.

```okayscript run
import okay.os
import okay.fs

string base = string("")
if (!os.Env("OKAY_TEST_DIR", ref base)) {
    base.Append(".")
}
string dir = fs.Join(base.AsStr(), "notes")
string file = fs.Join(dir.AsStr(), "today.txt")
try {
    try fs.MakeDirs(dir.AsStr())
    try fs.WriteAll(file.AsStr(), "first line\n")
    try fs.Append(file.AsStr(), "second line\n")
    string text = try fs.ReadAll(file.AsStr())
    os.Write(1, text.AsStr())
    fs.Info info = try fs.Stat(file.AsStr())
    print(info.size)
    List<string> names = try fs.ListDir(dir.AsStr())
    print(names[0].AsStr())
    try fs.ReadAll(fs.Join(dir.AsStr(), "missing.txt").AsStr())
    print("not reached")
} catch (os.IoError e) {
    print(os.ErrorText(e))
}
print(fs.FileName(file.AsStr()))
print(fs.Extension(file.AsStr()))
try {
    try fs.RemoveAll(dir.AsStr())
} catch (os.IoError e) {
    print(os.ErrorText(e))
}
print(fs.Exists(dir.AsStr()))
```

```output
first line
second line
23
today.txt
no such file or folder
today.txt
.txt
false
```

Reading a file in pieces with an open `File`:

```okayscript run
import okay.os
import okay.fs

string base = string("")
if (!os.Env("OKAY_TEST_DIR", ref base)) {
    base.Append(".")
}
string path = fs.Join(base.AsStr(), "numbers.txt")
try {
    fs.File f = try fs.Create(path.AsStr())
    for (long i = 0; i < 100; i++) {
        string piece = string("")
        piece.AppendI64(i)
        piece.Append(",")
        try f.Write(piece.AsStr())
    }
    try f.Close()
    fs.File g = try fs.Open(path.AsStr())
    string all = string("")
    long reads = 0
    while (try g.Read(ref all, 64) > 0) {
        reads++
    }
    print(reads)
    print(all.Length())
    print(all.Slice(0, 10))
} catch (os.IoError e) {
    print(os.ErrorText(e))
}
```

```output
5
290
0,1,2,3,4,
```

## okay.sync

File: `okayscript/okay/sync.okay`; `import okay.sync`. Tools to share data between threads. All three targets (locks
wait with `futex` on Linux, with SRW locks and condition variables on Windows). Rules and examples:
[Multithreading and Async](Multithreading-and-Async).

| Name | Signature | What it does | Panics |
|---|---|---|---|
| `Order` | `enum Order { Relaxed, Acquire, Release, AcqRel, SeqCst }` | memory orders (C11's meanings); each operation does at least what it asks | |
| `Fence` | `function Fence(Order order)` | a memory fence | |
| `Atomic<T>` | `public struct Atomic<T>` | one whole number (1, 2, 4 or 8 bytes), `bool`, `char`, plain enum or raw pointer that threads change without a lock (OS2086 for other types) | |
| `Atomic<T>(start)` | `constructor(T start)` | | |
| `Load` | `function Load(this, Order order) -> T` | reads | with `Release` or `AcqRel` |
| `Store` | `function Store(this, T v, Order order)` | writes | with `Acquire` or `AcqRel` |
| `Exchange` | `function Exchange(this, T v, Order order) -> T` | writes `v`, returns the value before | |
| `CompareExchange` | `function CompareExchange(this, T expected, T desired, Order order) -> T` | if the value is `expected` it becomes `desired`; returns the value before | |
| `Add`, `Sub` | `function Add(this, T v, Order order) -> T` | adds (subtracts), wrapping; returns the value before | |
| `And`, `Or`, `Xor` | `function And(this, T v, Order order) -> T` | bitwise; returns the value before | |
| `Mutex<T>` | `public struct Mutex<T>` | a lock with the data inside it | |
| `Mutex<T>(value)` | `constructor(own T value)` | | |
| `Lock` | `function Lock(this) -> Guard<T>` | waits for the lock; holds it until the Guard ends | |
| `Guard<T>` | `public struct Guard<T>` | access while the lock is held; cannot leave the function that locked (OS2088) | |
| `Guard.At` | `function At(ref this) -> ref T` | the data, to change, inside one statement | |
| `Guard.Get` | `function Get(this) -> ref T` | the data, to read, inside one statement | |
| `Guard` constructor | `constructor(ptr<T> d, ptr<unsigned int> l)` | **internal** (what `Lock` calls) | |
| `Channel<T>` | `public struct Channel<T>` | a bounded queue between threads (many senders, many receivers) | |
| `Channel<T>(capacity)` | `constructor(unsigned long capacity)` | | `a Channel needs room for at least 1 item` |
| `Send` | `function Send(this, own T value) -> bool` | waits while full; `false` (and the value cleaned up) after `Close` | |
| `Receive` | `function Receive(this, ref T out) -> bool` | waits while empty; the next item into `out`; `false` once closed and empty | |
| `Close` | `function Close(this)` | no more sends; receivers get the items left, then `false` | |
| `Shared<T>` | `public shareable class Shared<T>` | one T on the heap read by many threads; ends with its last owner | |
| `Shared<T>(v)` | `constructor(own T v)` | | |
| `Clone` | `function Clone(this) -> Shared<T>` | another owner (an atomic count) | |
| `Get` | `function Get(this) -> ref T` | the T, to read only (changing it through `Get` is OS2006) | |

## okay.thread

File: `okayscript/okay/thread.okay`; `import okay.thread` (required to use `spawn`, OS2080). All three targets (Linux
`clone` with a 1 MiB stack and a 1 MiB guard; Windows `CreateThread`). Not in objects (`--emit obj`, OS2087).

| Name | Signature | What it does |
|---|---|---|
| `spawn F(args)` | (language) | starts `F(args)` on a new thread; gives a `thread.Handle<R>` |
| `Handle<T>` | `public struct Handle<T>` | a running thread. If it ends without `Join`, its destructor waits for the thread. |
| `Join` | `function Join(own this) -> T` | waits for the thread; its function's result (`thread.NoResult` for a `void` function) |
| `Number` | `function Number(this) -> unsigned long` | the thread's number: 1 for the first started, 2 for the next... |
| `NoResult` | `public struct NoResult` | what `Join` gives for a function without a result |
| `Current` | `function Current() -> unsigned long` | the number of the thread running this (0 on the main thread) |
| `ParallelFor<J>` | `function ParallelFor<J>(sync.Shared<J> job, unsigned long count, unsigned long parts)` | runs `job.Get().Run(first, end)` over 0..count cut into `parts` nearly equal ranges, each on its own thread; returns when all are done. `J` needs a method `function Run(this, unsigned long first, unsigned long end)`. |
| `SpawnBlock`, `SpawnStart`, `ThreadEnter`, `ThreadLeave` | `unsafe` | **internal**: what the compiler's `spawn` calls |

```okayscript run
import okay.thread
import okay.sync

function SumRange(long from, long to) -> long {
    long s = 0
    for (long i = from; i < to; i++) {
        s += i
    }
    return s
}

var a = spawn SumRange(0, 500000)
var b = spawn SumRange(500000, 1000000)
print(a.Number())
print(b.Number())
print(a.Join() + b.Join())
print(thread.Current())
```

```output
1
2
499999500000
0
```

## okay.os.cmdline

File: `okayscript/okay/os/cmdline.okay`; `import okay.os.cmdline`. Windows command-line text: how a command line is split
into arguments and how arguments are quoted. Pure text functions, so they work (and are tested) on all three targets;
`okay.os` uses them on Windows.

| Name | Signature | What it does |
|---|---|---|
| `Split` | `function Split(string_view line) -> List<string>` | the arguments of a command line, program first. The program ends at the first space or tab, or is quoted. Then: 2n backslashes and `"` give n backslashes and start or end a quoted part; 2n+1 backslashes and `"` give n backslashes and a `"`; `""` inside a quoted part gives one `"`; other backslashes are themselves; `""` alone is an empty argument. |
| `AppendArgument` | `function AppendArgument(ref string line, string_view arg)` | appends `arg` quoted so that `Split` gives it back as one argument |
| `Join` | `function Join(string_view program, List<string> args) -> string` | the command line of `program` and `args` |

```okayscript run
import okay.os.cmdline as cl

List<string> parts = cl.Split("prog.exe one \"two three\" a\\\\\\\"b \"\"")
for (unsigned long i = 0; i < parts.Length(); i++) {
    print(parts[i].AsStr())
}
List<string> args = List<string>()
args.Push(string("has space"))
args.Push(string("plain"))
print(cl.Join("my tool", args).AsStr())
```

```output
prog.exe
one
two three
a\"b

"my tool" "has space" plain
```

## okay.os.layer (internal)

Files: `okayscript/okay/os/linux.okay` (Linux system calls) and `okayscript/okay/os/windows.okay` (kernel32.dll); both
are the module `okay.os.layer`, and the compiler picks the file for the target. `okay.os` and `okay.fs` are written on it;
use those instead. Each function returns 0 or a count when it works and a negative Linux error number when it fails
(Windows codes are turned into those).

| Function | Linux | Windows |
|---|---|---|
| `IsSeparator(unsigned char)` | `/` | `/` and `\` |
| `Args()` | the start code's argc/argv | `GetCommandLineW` and `cmdline.Split` |
| `Environment()`, `Env(name, ref out)` | the start code's environment | `GetEnvironmentStringsW`, `GetEnvironmentVariableW` |
| `MonotonicNs()`, `UnixTimeNs()` | `clock_gettime` | `QueryPerformanceCounter`, `GetSystemTimePreciseAsFileTime` |
| `SleepMs(ms)` | `nanosleep` | `Sleep` |
| `CpuCount()` | `sched_getaffinity` | `GetSystemInfo` |
| `CurrentDir(ref out)` | `getcwd` | `GetCurrentDirectoryW` |
| `Open(path, mode)`, `Read`, `Write`, `Close` | `openat`, `read`, `write`, `close` | `CreateFileW`, `ReadFile`, `WriteFile`, `CloseHandle` |
| `Stat(path, ref size, ref isDir, ref modifiedNs)` | `statx` | `GetFileAttributesExW` |
| `MakeDir`, `Remove`, `Rename`, `ListDir` | `mkdirat`, `unlinkat`, `renameat2`, `getdents64` | `CreateDirectoryW`, `RemoveDirectoryW`/`DeleteFileW`, `MoveFileExW`, `FindFirstFileW`/`FindNextFileW` |
| `Run(program, args, capture, ref output)` | `pipe2`, `clone`, `dup3`, `execve`, `wait4` | `CreatePipe`, `CreateProcessW`, `WaitForSingleObject`, `GetExitCodeProcess` |

## okay.arch.linux_x64 (low level)

`import okay.arch.linux_x64 as sys` gives direct system calls. It is built into the compiler (no `.okay` file).
Everything in it needs `unsafe`. It is how `okay.core` and `okay.os.layer` reach the operating system; ordinary programs
use `okay.os` and `okay.fs`.

- `sys.Syscall0(n)` to `sys.Syscall6(n, a, b, c, d, e, f)`: a system call with 0 to 6 `long` arguments; returns the
  result (`long`, a negative error number on failure).
- Call-number constants with the Linux x86-64 names: `READ`, `WRITE`, `OPEN`, `CLOSE`, `OPENAT`, `WRITEV`, `GETPID`,
  `EXIT`, `EXIT_GROUP`, `MMAP`, `MUNMAP`, `FUTEX`, `SCHED_YIELD`, `MPROTECT`, `GETDENTS64`, `STATX`, `MKDIRAT`,
  `UNLINKAT`, `RENAMEAT2`, `GETCWD`, `CLOCK_GETTIME`, `NANOSLEEP`, `SCHED_GETAFFINITY`, `PIPE2`, `DUP3`, `CLONE`,
  `EXECVE`, `WAIT4`.
- **Targets.** On linux-x64 any number works. On linux-arm64 the number must be one of these constants (the compiler
  turns it into the ARM64 number; `OPEN` does not exist there, OS2031). On windows-x64 only `READ`, `WRITE`, `WRITEV`,
  `GETPID`, `EXIT`, `EXIT_GROUP`, `MMAP`, `MUNMAP`, `FUTEX`, `SCHED_YIELD` and `MPROTECT` work, through kernel32
  (OS2031 for the others).
- Also: `ProcessArgs` (argc and argv; not on Windows, OS2031), and the **internal** thread and atomic intrinsics
  (`AtomicLoad`, `AtomicStore`, `AtomicStoreRelease`, `AtomicExchange`, `AtomicCompareExchange`, `AtomicAdd`,
  `AtomicFence`, `SpinHint`, `ThreadPointer`, `SetThreadPointer`, `StartThread`, `EndThread`, `OnWindows`,
  `ThreadLocalImage`, `ThreadLocalSize`, `ThreadsUsed`), `FramePointer` and `TraceTable` that `okay.sync`,
  `okay.thread` and the panic code use.

```okayscript run
import okay.arch.linux_x64 as sys

string_view text = "written by a system call\n"
unsafe {
    long n = sys.Syscall3(sys.WRITE, 1, text.Data() as long, text.Length() as long)
    print(n)
    print(sys.Syscall3(sys.WRITE, 99, text.Data() as long, 1))
}
```

```output
written by a system call
25
-9
```

## Not in the library

Planned or missing; none of these exist today (the design note's section 8 lists the planned modules):

- `okay.io` (buffered readers and writers), `okay.net` (sockets), `okay.async` (see
  [Multithreading and Async](Multithreading-and-Async#async-and-await)), `okay.time` (dates, calendars and time zones),
  regular expressions, random numbers (write a generator with `*%` and `+%`), `Set<T>`.
- Formatting with placeholders (`"{} items"`): build text with `string.Append...` instead.
- `sync.Once`, `sync.WaitGroup`, read-write locks, timed waits, thread pools (design note 30.7).
- Checked integer operations (`CheckedAdd`) named in design note 3.2; debug builds already panic on overflow, and
  the operators `+%`, `-%`, `*%` cover wrapping on purpose.
- Unicode tables (upper and lower case, character classes): not in the library (the project adds no third-party data
  tables such as Unicode's, CLAUDE.md rule 19a).

## Names kept for now

Status: **Implemented** under these names; **the owner decides** whether they are renamed.

The type names changed on 2026-12-04 (`i64` is now `long`, `f64` `double`, `str` `string_view`, and so on), but
function, method and constant names that contain an old type name were **not** renamed in that change. They work
exactly as described on this page, under these names, until the owner decides:

| Kept name | Where | The type it is about |
|---|---|---|
| `ParseI64`, `ParseF64`, `ParseF64Status` | okay.text | `long`, `double` |
| `AppendI64`, `AppendU64`, `AppendF64` | `string` methods | `long`, `unsigned long`, `double` |
| `AsStr` | `string` method | `string_view` |
| `PrintI64`, `PrintU64`, `PrintF64`, `PrintF32`, `PrintStr`, `FormatF64` | okay.core | `long`, `unsigned long`, `double`, `float`, `string_view` |
| `StrEq`, `StrFind`, `StrStarts`, `StrEnds` | okay.core | `string_view` |
| `HashU64`, `HashStr` | okay.collections | `unsigned long`, `string_view` |

**Renamed in round E2** (owner default, 2026-12-05: one generic name for every number type; the old names are refused
with OS2120, which names the new one, and `scripts/okayscript_migrate_types.py` rewrites them): every `...F32`
function of okay.math (`SinF32`, `CosF32`, `TanF32`, `AsinF32`, `AcosF32`, `AtanF32`, `Atan2F32`, `ExpF32`, `Exp2F32`,
`LogF32`, `Log2F32`, `Log10F32`, `PowF32`, `HypotF32`, `FmodF32`, `AbsF32`, `MinF32`, `MaxF32`, `ClampF32`,
`CopySignF32`, `CeilF32`, `RoundF32`, `TruncF32`, `IsNanF32`, `IsInfF32`, `IsFiniteF32`, `BitsF32`, `FromBitsF32`) is
now the name without `F32`, and `PI_F32`, `TAU_F32`, `E_F32`, `INF_F32`, `NAN_F32` are `PI`, `TAU`, `E`, `INF`, `NAN`.

## Sources

- `okayscript/okay/core.okay`, `mem.okay`, `collections.okay`, `text.okay`, `dynamic.okay`, `math.okay`, `os.okay`, `fs.okay`,
  `sync.okay`, `thread.okay`, `os/cmdline.okay`, `os/linux.okay`, `os/windows.okay`: every public name, its comment
  and its code.
- `okayscript/native/src/Check.cpp`: `print`, `panic`, `SizeOf`, `NeedsCleanup`, `Hash`, `Equal`, `CheckIndex`,
  `CleanupAt`, `CleanupAndFree`, the `math.` intrinsics, the `string_view` methods and `okay.arch.linux_x64`;
  `okayscript/native/src/Target.cpp` (the system-call table).
- Design: `docs/scripting/okayscript_systems_design.md` sections 8, 22, 24 (okay.math), 28 (okay.os, okay.fs), 30
  (okay.sync, okay.thread), 35 (IoError), 43 (`float` math), 62 (okay.dynamic).
- Tests: `okayscript/native/tests/run/` (`string_basic`, `list_basic`, `map_basic`, `std_math`, `fs_files`, `os_*`,
  `thread_*`, `parse_f64_exact`, `dynamic_*`), `okayscript/native/tests/math/` (the comparison with the C library).
