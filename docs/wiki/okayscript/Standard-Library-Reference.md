# Standard Library Reference

This page lists every public type, function, method and constant of the OkayScript standard library for compiled
module files: the files in `okayscript/okay/` (`core`, `mem`, `collections`, `text`, `dynamic`, `json`, `binary`, `math`,
`meta`, `os`, `fs`, `io`, `sync`, `thread`, `os/cmdline`, and the per-system layer `os/linux` and `os/windows`), plus the compiler's built-in functions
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
- [okay.crypto](#okaycrypto)
- [okay.collections (prelude)](#okaycollections-prelude)
- [okay.cache](#okaycache)
- [okay.text (prelude)](#okaytext-prelude)
- [okay.unicode](#okayunicode)
- [okay.unicode.chars](#okayunicodechars)
- [okay.unicode.normal](#okayunicodenormal)
- [okay.hash](#okayhash)
- [okay.checksum](#okaychecksum)
- [okay.base64](#okaybase64)
- [okay.regex](#okayregex)
- [okay.csv](#okaycsv)
- [okay.ini](#okayini)
- [okay.toml](#okaytoml)
- [okay.xml](#okayxml)
- [okay.log](#okaylog)
- [okay.dynamic](#okaydynamic)
- [okay.json](#okayjson)
- [okay.jwt](#okayjwt)
- [okay.binary](#okaybinary)
- [okay.protobuf](#okayprotobuf)
- [okay.tiles](#okaytiles)
- [okay.mvt](#okaymvt)
- [okay.osm](#okayosm)
- [okay.math](#okaymath)
- [okay.geometry](#okaygeometry)
- [okay.spatial](#okayspatial)
- [okay.bigint](#okaybigint)
- [okay.decimal](#okaydecimal)
- [okay.meta](#okaymeta)
- [okay.random](#okayrandom)
- [okay.time](#okaytime)
- [okay.test](#okaytest)
- [okay.os](#okayos)
- [okay.fs](#okayfs)
- [okay.io](#okayio)
- [okay.sync](#okaysync)
- [okay.thread](#okaythread)
- [okay.async](#okayasync)
- [okay.process](#okayprocess)
- [okay.jobs](#okayjobs)
- [okay.metrics](#okaymetrics)
- [okay.net](#okaynet)
- [okay.http](#okayhttp)
- [okay.http's web modules](#okayhttps-web-modules)
- [okay.html](#okayhtml)
- [okay.tls](#okaytls)
- [okay.https](#okayhttps)
- [okay.supabase](#okaysupabase)
- [okay.net.dns](#okaynetdns)
- [okay.pdf](#okaypdf)
- [okay.mime](#okaymime)
- [okay.smtp](#okaysmtp)
- [okay.sasl](#okaysasl)
- [okay.pop3](#okaypop3)
- [okay.imap](#okayimap)
- [okay.web](#okayweb)
  - [okay.web.hydrate](#okaywebhydrate)
  - [okay.web.route](#okaywebroute)
  - [okay.web.websocket](#okaywebwebsocket)
  - [okay.web.indexeddb](#okaywebindexeddb)
  - [okay.web.canvas](#okaywebcanvas)
- [okay.os.cmdline](#okayoscmdline)
- [okay.window](#okaywindow)
- [okay.window.controls](#okaywindowcontrols)
- [okay.os.layer (internal)](#okayoslayer-internal)
- [okay.net.layer (internal)](#okaynetlayer-internal)
- [okay.arch.linux_x64 (low level)](#okayarchlinux_x64-low-level)
- [okay.zone](#okayzone)
- [okay.geo](#okaygeo)
- [okay.locale](#okaylocale)
- [okay.config](#okayconfig)
- [okay.compress](#okaycompress)
- [okay.archive](#okayarchive)
- [okay.zip](#okayzip)
- [okay.tar](#okaytar)
- [okay.image](#okayimage)
- [okay.audio](#okayaudio)
- [okay.audio.flac](#okayaudioflac)
- [okay.cbor](#okaycbor)
- [okay.msgpack](#okaymsgpack)
- [okay.db and its drivers (databases)](#okaydb-and-its-drivers-databases)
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
| `print(x)` | writes `x` and a newline to standard output. `x` is a whole number, a float (the shortest text that reads back as the same value), a `char`, a `bool` (`true`/`false`) or a `string_view`; since round E3 also anything with text: a `string`, an enum (its case's name, then its values), an array, a `List`, a `Map`, a `T?`, and a struct or class with `AppendText` (okay.core's Text), through okay.core's `PrintText`. `print()` writes only a newline. | anything else is OS2002 |
| `panic("message")` | stops the program: `panic: message` and a stack trace on standard error, exit code 70. Takes any text: a literal, a `string_view`, a `string` or `$".."` (since 2026-12-12, design note 211; a number is OS2002). A function may end with it instead of `return`. | always panics |
| `SizeOf<T>()` | the size of `T` in bytes (an `unsigned long` constant) | |
| `NeedsCleanup<T>()` | `true` when `T` needs cleanup (a `bool` constant) | |
| `Hash(x)` | an `unsigned long` hash of a whole number, `bool`, `char`, plain enum or `string_view` (okay.collections' `HashU64` / `HashStr`), a float (`HashF32` / `HashF64`, round E3), or `x.Hash()` for a struct, an array or an enum with values | OS2002 for other types |
| `x.Hash()`, `x.Compare(y)`, `x.Copy()`, `x.AppendText(ref s)`, `e.Name()` | round E3: what okay.core's Hashing, Ordered, Copying and Text give, built in for the numbers, `bool`, `char`, `string_view`, arrays (item by item) and enums (case, then values; a plain enum hashes and compares as its number); `Copy()` of any value that owns nothing is the value itself; `e.Name()` the case's name. A struct's own methods come first. | OS2010 where the type has none |
| `Equal(a, b)` | `a == b`, or `a.Equals(b)` for a struct | |
| `CheckIndex(unsigned long i, unsigned long n)` | panics with `index out of bounds (index i, length n)` unless `i < n` | panic |
| `CleanupAt(p)` | **unsafe**: runs the cleanup of the value `p` points at | OS2009 outside `unsafe` |
| `CleanupAndFree(p, size)` | **unsafe**: `CleanupAt(p)`, then `Free` of its block (how `Box` ends) | OS2009 outside `unsafe` |
| `math.Sqrt(x)` | square root of a `float` or `double`, correctly rounded (one CPU instruction) | OS2002 for an integer |
| `math.Floor(x)` | the largest whole number not above `x` (`float` or `double`; -0.0, NaN and infinities are returned unchanged) | |
| `math.AddOverflows(a, b)`, `SubOverflows`, `MulOverflows`, `DivOverflows` | whether the exact result of `a + b` (`-`, `*`, `/`) is no value of the operands' integer type, a `bool` (design note 116; the CPU's overflow or carry flag for 64-bit operands) | OS2002 for a float or two different types |
| `math.CountOnes(x)`, `math.LeadingZeros(x)`, `math.TrailingZeros(x)` | design note 116: how many bits of a whole number are 1; how many 0 bits are above its highest 1 bit; below its lowest 1 bit (the type's width for 0). An `int`. One or two CPU instructions where the CPU has them | OS2002 for a float or a `bool` |
| `math.RotateLeft(x, n)`, `math.RotateRight(x, n)` | the bits of a whole number turned round by `n` places, in its own width; `n` is any whole number, taken modulo the width (a negative `n` turns the other way). One instruction for 32 and 64 bits | OS2002 |
| `math.SwapBytes(x)` | the bytes of a whole number in the opposite order (big-endian to little-endian and back) | OS2002 |
| `math.MinValue<T>()`, `math.MaxValue<T>()` | the smallest and largest value of an integer type, constants (design note 116) | OS2002 for another type |
| `math.Narrow<To>(x)` | a whole number as another integer type, `None` when `To` does not have that value (design note 116) | OS2002 for a float; OS2056 without `<To>` |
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
| `s.Find(t)` | the byte offset of the first `t` in `s` (`long`), or -1; an empty `t` is found at 0. Round E5: was `find` (now OS2153) |
| `s.StartsWith(t)`, `s.EndsWith(t)` | `bool`. Round E5: were `startsWith`, `endsWith` (now OS2153) |
| `s.Trim()`, `s.Split(sep)`, `s.Replace(a, b)` ... | round E5, **Implemented**: every okay.text function whose first parameter is a `string_view` is also a method of `string_view` and of `string` ([okay.text](#okaytext-prelude)) |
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
| `Utf8Decode` | `unsafe function Utf8Decode(ptr<unsigned char> p, unsigned long left, ptr<unsigned int> out) -> unsigned long` | decodes the character at `p` into `out`; returns its byte count. Invalid bytes give U+FFFD and take their "maximal subpart" (the bytes of the sequence that were right so far, at least 1), as Unicode section 3.9 says. (`unsafe` since round E8: it reads `left` bytes at `p`, which nothing checks) |
| `Utf8DecodeAt` | `function Utf8DecodeAt(unsigned char[] bytes, unsigned long at, ref unsigned int cp) -> unsigned long` | round E8, the safe form on a slice: the character at byte `at` into `cp`, and its byte count (at or past the end: 0, `cp` 0) |
| `Utf8EncodeAt` | `function Utf8EncodeAt(unsigned int cp, unsigned char[] out, unsigned long at) -> unsigned long` | round E8, the safe form on a slice: `cp` as UTF-8 at byte `at` of `out` (U+FFFD for a value that is not a Unicode scalar); returns how many bytes; past the end of `out` is a panic |
| `StrEq`, `StrFind`, `StrStarts`, `StrEnds` | `function StrEq(string_view a, string_view b) -> bool` and so on | what `==`, `Find`, `StartsWith`, `EndsWith` on `string_view` call |
| `StrCompare` | `function StrCompare(string_view a, string_view b) -> int` | what `<`, `<=`, `>`, `>=` and `Compare` on text call: below 0, 0 or above 0, by bytes |
| `Ordered` | `public interface Ordered { function Compare(this, Self other) -> int }` | the constraint of values that can be put in order (round E2): every number, `char`, `string_view` and `string`, and a struct that lists it; a constraint only, never the type of a value (OS2122). On numbers and `char`, `x.Compare(y)` is built in (a NaN gives 0). Round E3: a struct that lists it without writing Compare gets one made field by field (the first field that differs decides) |
| `Equality` | `public interface Equality { function Equals(this, Self other) -> bool }` | round E3: listed by a struct or class, `Equals` is made field by field (`a == o.a && b == o.b ...`); gives `==`, `!=` and Map keys ([Structures and Objects](Structures-and-Objects#made-from-the-fields-equality-hashing-ordered-copying-text)) |
| `Hashing` | `public interface Hashing { function Hash(this) -> unsigned long }` | round E3: `Hash` made from the fields' hashes in order (`h * 31 + next`, wrapping) |
| `Copying` | `public interface Copying { function Copy(this) -> Self }` | round E3: `Copy` made field by field; each field that owns something gets its own copy |
| `Text` | `public interface Text { function AppendText(this, ref string out) }` | round E3: `AppendText` made as `Name { field = value, ... }`; what `print` writes |
| `PrintText` | `function PrintText<T>(T value)` | round E3: what `print(x)` calls for a value with text: its AppendText, then a newline |
| `Tuple2`, `Tuple3`, `Tuple4` | `public struct Tuple2<A, B> : Equality, Hashing, Ordered, Copying` and so on | round E6: the tuple types `(A, B)` .. `(A, B, C, D)` ([Language Reference](Language-Reference#tuples)); written with parentheses, named that way in messages; `==`, Hash, `<` and Copy from the items, text `(a, b)` (`TupleText`) |
| `SliceEquals`, `SliceHash`, `SliceCompare`, `SliceText` | `function SliceEquals<T>(T[] a, T[] b) -> bool` and so on | round E3: what `==`, `Hash()`, `Compare` and `AppendText` on arrays call: item by item (text `[1, 2, 3]`) |
| `EnumEquals`, `EnumHash`, `EnumCompare`, `EnumCopy`, `EnumText` | `function EnumEquals<E>(E a, E b) -> bool` and so on | round E3: what `==`, `Hash()`, `Compare`, `Copy()` and `AppendText` on an enum with values call: the case, then its values in order (text `Rect(2.0, 3.0)`), written with okay.meta's `meta.Cases` |
| `FormatF32` | `unsafe function FormatF32(float v, ptr<unsigned char> out) -> unsigned long` | round E3: the shortest text of a `float` (as `print` shows it) into `out` (room for 64 bytes); returns its length |
| `BigSet`, `BigMul`, `BigShl`, `BigMulPow10`, `BigCmp`, `BigAdd`, `BigSub`, `BigShr1`, `BigBitLength`, `BigShr`, `BigBit`, `BigAnyBelow`, `BigAddSmall`, `BigDivSmall` | `unsafe`, on arrays of 32-bit limbs | **internal**: big-integer arithmetic for exact float printing, `ParseF64` and (round E5) `AppendFixed` |
| `PanicSite` | `unsafe function PanicSite(ptr<unsigned long> site, long a, long b, long c)` | **internal**: what a failed check calls to print its panic (`unsafe` since round E8, as `MainError` and `ClassLeakCheck`: compiled code calls them with its own records; from safe code they would read any address) |
| `ClassLeakCheck` | `unsafe function ClassLeakCheck(ptr<unsigned long> sites)` | **internal**: the debug leak report at the end of `main` |

## okay.mem (prelude)

File: `okayscript/okay/mem.okay`. The heap allocator, `Box<T>`, and the live counts. All three targets (memory from
`mmap`/`munmap` on Linux, `VirtualAlloc`/`VirtualFree` on Windows). Details and examples:
[Memory Management](Memory-Management#the-heap-okaymem).

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Alloc` | `unsafe function Alloc(unsigned long size) -> ptr<unsigned char>` | `size` bytes (at least 1), 16-byte aligned, not cleared | panic `out of memory` |
| `Free` | `unsafe function Free(ptr<unsigned char> p, unsigned long size)` | gives back a block with the size it was made with; null does nothing | wrong use is undefined |
| `Realloc` | `unsafe function Realloc(ptr<unsigned char> p, unsigned long oldSize, unsigned long newSize) -> ptr<unsigned char>` | resizes: the same block when both sizes are in one size class, else a copy | panic `out of memory` |
| `CopyBytes` | `unsafe function CopyBytes(ptr<unsigned char> to, ptr<unsigned char> from, unsigned long n)` | copies `n` bytes (not overlapping) | on wasm32, 64 bytes or more are one `memory.copy` (2026-12-12) |
| `MoveBytes` | `unsafe function MoveBytes(ptr<unsigned char> to, ptr<unsigned char> from, unsigned long n)` | copies `n` bytes (may overlap) | on wasm32, 64 bytes or more are one `memory.copy` |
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
on Linux. **Where:** Windows programs and objects (kernel32's LoadLibraryW, GetProcAddress, FreeLibrary, declared once in okay.os.layer's Windows file, which okay.window's Windows part uses too); linux-x64
programs (**Tested and functional** since 2026-12-12: a program that imports okay.dylib is *hosted*, dynamically linked
to the C library, which starts it, so dlopen, dlsym and dlclose work; its threads are started by the C library too);
Linux x64 and ARM64 objects (`--emit obj`, through the C or C++ program's dlopen). A linux-arm64 program has no C
library yet, so `import okay.dylib` there is refused (OS2040). wasm32 (Experimental): the import is allowed (so
okay.crypto and okay.tls can have wasm32 paths) and `Open` fails with `Failed` (a WebAssembly program has no shared
libraries). Real Windows and ARM64 runs are partly done: the
`plugin` interop program runs on real Windows in CI (`okaycodegen-run`); ARM64 is checked with the simulator only.
Details: [Native Library
Interoperability](Native-Library-Interoperability#loading-libraries-while-running).

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Open` | `function Open(string_view path) -> Library throws LibraryError` | loads the library | `NotFound`, `NotALibrary`, `InvalidName`, `Failed` (also for a folder, on every system) |
| `Library.Symbol` | `function Symbol(this, string_view name) -> ptr<unsigned char> throws LibraryError` | the address of a function or variable | `NoSuchSymbol`, `InvalidName`, `Closed` |
| `Library.Close` | `function Close(ref this) throws LibraryError` | lets the library go (not done by itself at the end of scope: pointers taken from it would point at unloaded code) | `Closed`, `Failed` |
| `Library.IsOpen` | `function IsOpen(this) -> bool` | whether it is loaded | |
| `ErrorText` | `function ErrorText(LibraryError e) -> string_view` | the error in words | |
| `LibraryError` | `NotFound`, `NotALibrary`, `NoSuchSymbol`, `InvalidName`, `Closed`, `Failed(string reason)` | why | |

## okay.crypto

File: `okayscript/okay/crypto.okay` (design note 198). **Status: Tested and functional** on linux-x64 (published test
vectors, `tests/run/crypto_vectors.okay`); **Implemented but untested** on windows-x64 (libsodium.dll and the system's
bcrypt.dll; nothing was run on Windows); refused in linux-arm64 programs (it loads libraries: OS2040, see okay.dylib).
**wasm32: Experimental** (tested in headless Chromium, not yet on Deno): `Sha1`, `Sha256`, `Sha512`, `HmacSha256`,
`HmacSha512` and `Pbkdf2Sha256` go to the host's Web Crypto (`crypto.subtle`, the browser's or Deno's) while the program
waits (JSPI), `RandomBytes` and `RandomBelow` to `crypto.getRandomValues`, and `Equal` compares HMACs of both inputs
under a fresh random key (Web Crypto has no constant-time compare); the same bytes as libsodium and OpenSSL on
linux-x64 (`okayscript/native/tests/wasm/crypto/`). Called from main or a `waiting` export only: elsewhere they throw
`Unavailable`. **Not implemented** on wasm32: `Blake2b`, `PasswordHash`, `PasswordVerify`, `PasswordNeedsRehash`,
`DeriveKey` (Argon2id), signatures, key exchange and encryption: they need libsodium and throw `Unavailable`.
OkayScript never implements a cryptographic algorithm itself: everything here is a call into a vetted library loaded
while the program runs (the owner allowed third-party code for cryptography only, 2026-12-12):

- **libsodium** (ISC licence) for hashes, HMAC, Argon2id, Ed25519, X25519 and XChaCha20-Poly1305: `libsodium.so.26`,
  `.so.23` or `libsodium.so` on Linux (`apt install libsodium23`), `libsodium.dll` beside the program or on `PATH` on
  Windows.
- **libcrypto** (OpenSSL, Apache 2.0) on Linux for `Sha1` and `Pbkdf2Sha256` (`libcrypto.so.3` or `.so.1.1`); the
  system's own `bcrypt.dll` on Windows instead.
- **No library** for `RandomBytes` and `RandomBelow`: the operating system's source (Linux `getrandom`, Windows
  `BCryptGenRandom`).

A missing library is the error `Unavailable` with its name; nothing is loaded until a function needs it, and then once
per program (safe on several threads). Byte strings go in as `string_view` and come out as `string` (any bytes; use
`HexEncode` or `okay.base64` to show them).

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `RandomBytes` | `function RandomBytes(unsigned long n) -> string throws CryptoError` | `n` secure random bytes (tokens, keys, salts, nonces) | `Failed` if the system's source fails |
| `RandomBelow` | `function RandomBelow(unsigned long upper) -> unsigned long throws CryptoError` | a uniform secure random number in `[0, upper)` (no modulo bias) | `BadInput` for 0 |
| `Sha256`, `Sha512` | `function Sha256(string_view data) -> string throws CryptoError` | SHA-256 (32 bytes), SHA-512 (64 bytes), FIPS 180-4 | `Unavailable` |
| `Blake2b` | `function Blake2b(string_view data, unsigned long size = 32, string_view key = "") -> string throws CryptoError` | BLAKE2b (RFC 7693), 16 to 64 bytes, optionally keyed (16 to 64 bytes) | `BadInput`, `Unavailable` |
| `HmacSha256`, `HmacSha512` | `function HmacSha256(string_view key, string_view data) -> string throws CryptoError` | HMAC (RFC 2104) with a key of any length | `Unavailable` |
| `Sha1` | `function Sha1(string_view data) -> string throws CryptoError` | SHA-1, 20 bytes. **Not for security** (collisions can be made): only for protocols that require it, such as the WebSocket handshake (RFC 6455) | `Unavailable` |
| `Pbkdf2Sha256` | `function Pbkdf2Sha256(string_view password, string_view salt, unsigned int iterations, unsigned long size) -> string throws CryptoError` | PBKDF2-HMAC-SHA-256 (RFC 8018), 1 to 1024 bytes: SCRAM-SHA-256's `Hi()` (RFC 7677). To store passwords use `PasswordHash` | `BadInput`, `Unavailable` |
| `PasswordHash` | `function PasswordHash(string_view password) -> string throws CryptoError` | an Argon2id storage string with its own salt and cost (`$argon2id$v=19$m=65536,t=2,p=1$...`) | `Failed` (out of memory) |
| `PasswordVerify` | `function PasswordVerify(string_view stored, string_view password) -> bool throws CryptoError` | whether `password` matches `stored` (false for a damaged string) | `Unavailable` |
| `PasswordNeedsRehash` | `function PasswordNeedsRehash(string_view stored) -> bool throws CryptoError` | whether `stored` uses another cost than `PasswordHash` now does | `Unavailable` |
| `DeriveKey` | `function DeriveKey(string_view password, string_view salt, unsigned long size = 32) -> string throws CryptoError` | an Argon2id key from a password and a 16-byte salt | `BadInput`, `Failed` |
| `SignKeyPair`, `SignKeyPairFromSeed` | `function SignKeyPairFromSeed(string_view seed) -> SignKeys throws CryptoError` | an Ed25519 key pair (`publicKey` 32 bytes, `secretKey` 64), random or from a 32-byte seed (RFC 8032) | `BadInput` |
| `Sign` | `function Sign(string_view secretKey, string_view message) -> string throws CryptoError` | the 64-byte Ed25519 signature | `BadInput` |
| `Verify` | `function Verify(string_view publicKey, string_view message, string_view signature) -> bool throws CryptoError` | whether the signature is valid (false for wrong sizes) | `Unavailable` |
| `ExchangeKeyPair`, `ExchangeKeyPairFromSecret` | `function ExchangeKeyPairFromSecret(string_view secret) -> ExchangeKeys throws CryptoError` | an X25519 key pair (RFC 7748), 32 bytes each | `BadInput` |
| `SharedSecret` | `function SharedSecret(string_view mySecret, string_view theirPublic) -> string throws CryptoError` | the 32-byte X25519 shared secret (hash it before use) | `BadInput`, `Failed` for a weak public key |
| `NewKey`, `NewNonce` | `function NewKey() -> string throws CryptoError` | a random 32-byte key, a random 24-byte nonce | |
| `Encrypt` | `function Encrypt(string_view key, string_view nonce, string_view plain, string_view extra = "") -> string throws CryptoError` | XChaCha20-Poly1305: the ciphertext and a 16-byte tag; `extra` is authenticated, not encrypted. Never reuse a nonce with one key | `BadInput` |
| `Decrypt` | `function Decrypt(string_view key, string_view nonce, string_view sealed, string_view extra = "") -> string throws CryptoError` | the plain text after checking the tag | `NotAuthentic`, `BadInput` |
| `Seal`, `Open` | `function Seal(string_view key, string_view plain, string_view extra = "") -> string throws CryptoError` | `Encrypt` with a new random nonce put first; `Open` reads it back | `NotAuthentic` |
| `Equal` | `function Equal(string_view a, string_view b) -> bool throws CryptoError` | comparison in constant time (for tags and tokens) | `Unavailable` |
| `Wipe` | `function Wipe(ref string s)` | zeroes the string's bytes and empties it | |
| `ErrorText` | `function ErrorText(CryptoError e) -> string_view` | the error in words | |
| `CryptoError` | `Unavailable(string why)`, `BadInput(string why)`, `NotAuthentic`, `Failed(string why)` | why | |
| sizes | `kSha256Size` 32, `kSha512Size` 64, `kSha1Size` 20, `kSignPublicSize` 32, `kSignSecretSize` 64, `kSignatureSize` 64, `kSeedSize` 32, `kExchangeSize` 32, `kKeySize` 32, `kNonceSize` 24, `kTagSize` 16, `kSaltSize` 16 | | |

```okayscript run
import okay.crypto as crypto

function main() throws crypto.CryptoError {
    print(HexEncode(try crypto.Sha256("abc")))
    string stored = try crypto.PasswordHash("correct horse")
    print(try crypto.PasswordVerify(stored, "correct horse"))
    string key = try crypto.NewKey()
    string box = try crypto.Seal(key, "a secret")
    print(try crypto.Open(key, box))
}
```

```output
ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad
true
a secret
```

Not there yet: streaming (incremental) hashing, RSA and ECDSA (P-256) signatures, AES-GCM, HKDF, certificates. TLS is
planned on the same libraries ([Language Development Roadmap](Language-Development-Roadmap)).

## okay.collections (prelude)

File: `okayscript/okay/collections.okay`. `List<T>`, `Map<K, V>`, sorting, and (design note 113) `SortedMap`, `SortedSet`
and `PriorityQueue` (the hash functions are
[okay.hash](#okayhash)'s since round E5). All three targets. Every member with its panics and examples: [Arrays and
Collections](Arrays-and-Collections).

| Name | Signature | What it does | Panics |
|---|---|---|---|
| `List<T>` | `public struct List<T>` | growable array; `List<T>()` is empty | |
| `Length` | `function Length(this) -> unsigned long` | item count | |
| `Reserve` | `function Reserve(ref this, unsigned long need)` | room for at least `need` items | `out of memory` |
| `Add`, `Push` | `function Add(ref this, own T value)`, `function Push(ref this, own T value)` | adds at the end (the same; `Add` since 2026-12-10, design note 126) | `out of memory` |
| `RemoveLast`, `Pop` | `function RemoveLast(ref this) -> T`, `function Pop(ref this) -> T` | takes the last item out | `RemoveLast on an empty List`, `Pop on an empty List` |
| `Remove` | `function Remove(ref this, T value) -> bool` | design note 126: takes out the first item equal to `value`; `false` when there is none | |
| `Contains` | `function Contains(this, T value) -> bool` | design note 126: is an item equal to `value` | |
| `Count`, `Find` | `xs.Count()`, `xs.Count(f)`, `xs.Find(f)` | design note 126: the [queries](Arrays-and-Collections#queries) CountOf and FindFirst (`Count()` of a List is `Length()`) | |
| `At` | `function At(ref this, unsigned long i) -> ref T` | item i to change; `list[i] = v` | `index out of bounds` |
| `Get` | `function Get(this, unsigned long i) -> ref T` | item i to read; `list[i]` | `index out of bounds` |
| `Insert` | `function Insert(ref this, unsigned long i, own T value)` | inserts at i (0 to Length()) | `index out of bounds` |
| `RemoveAt` | `function RemoveAt(ref this, unsigned long i) -> T` | takes item i out | `index out of bounds` |
| `Clear` | `function Clear(ref this)` | cleans up every item; keeps the room | |
| `Join` | `function Join(this, string_view sep) -> string` | round E5: the items' text (their AppendText) with `sep` between them, the reverse of okay.text's `Split` | |
| `JoinInside` | `function JoinInside(string_view folder, string_view name, ref string out) -> bool` | `name` (a relative path from outside, such as an archive entry) joined to `folder`; false when it could reach outside it or means something else somewhere: empty, a leading `/`, any `\`, `:` or 0 byte, or a `..` name (`.` and empty names are dropped) | |
| `Swap` | `function Swap(ref this, unsigned long i, unsigned long j)` | swaps two items | `index out of bounds` |
| `Sort` | `function Sort(ref this)` | ascending by `<` (introsort, not stable) | |
| `SortBy` | `function SortBy<F: (T, T) => bool>(ref this, F before)` | in the order `before` gives (not stable); round E6: F is the lambda's own type, so the sort calls it directly | |
| `PartialSort`, `PartialSortBy` | `function PartialSort(ref this, unsigned long n)`, `function PartialSortBy<F: (T, T) => bool>(ref this, unsigned long n, F before)` | design note 184, **Implemented**: the `n` first items in order (`xs.PartialSort(10)`: the ten smallest, smallest first), the rest after them in no promised order; O(length log n) (a heap of n). `n` at or above the length sorts everything. Also in `okayscript script` | |
| `Reverse` | `function Reverse(ref this)` | design note 184, **Implemented**: the items in the opposite order, in place | |
| `Items` | `function Items(this) -> T[]` | round E6: the items as a slice; the view rule ends it when the List changes (OS2155) | |
| `Equals`, `Hash`, `Compare`, `Copy`, `AppendText` | `function Equals(this, List<T> other) -> bool` and so on | round E3: item by item with the items' own; `Compare` is the first item that differs (a shorter List that is the start of the other comes first); text `[a, b]`. Each is checked only when used, so a List has it when its items do | |
| `Map<K, V>` | `public struct Map<K, V>` | hash table; `Map<K, V>()` is empty | |
| `Length` | `function Length(this) -> unsigned long` | key count | |
| `Has` | `function Has(this, K key) -> bool` | is the key there | |
| `Get` | `function Get(this, K key) -> ref V` | the value to read; `map[key]` | `the Map has no such key` |
| `At` | `function At(ref this, K key) -> ref V` | the value to change; `map[key] += v` (the key must be there; `map[key] = v` is `Set` and adds it, since 2026-12-12) | `the Map has no such key` |
| `Set` | `function Set(ref this, own K key, own V value)` | adds or replaces | `out of memory` |
| `Remove` | `function Remove(ref this, K key) -> bool` | removes; `false` when missing | |
| `Add` | `function Add(ref this, own K key, own V value) -> bool` | design note 126: sets the key only when it is missing; `true` when added | `out of memory` |
| `Contains` | `function Contains(this, K key) -> bool` | design note 126: the same as `Has` | |
| `Clear` | `function Clear(ref this)` | design note 126: removes every key and value; keeps the room | |
| `Slots` | `function Slots(this) -> unsigned long` | the slot count, to walk every entry | |
| `Filled` | `function Filled(this, unsigned long slot) -> bool` | does slot hold an entry | `index out of bounds` |
| `KeyAt` | `function KeyAt(this, unsigned long slot) -> ref K` | key in a filled slot | `this slot of the Map is empty` |
| `ValueAt` | `function ValueAt(ref this, unsigned long slot) -> ref V` | value in a filled slot | `this slot of the Map is empty` |
| `Equals`, `Copy`, `AppendText` | `function Equals(this, Map<K, V> other) -> bool` and so on | round E3: the same keys with equal values (any order); a copy of every key and value; text `{key: value, ...}` in slot order | |
| `Resize` | `function Resize(ref this, unsigned long n, T fill)` | design note 113, **Implemented**: exactly `n` items: the ones past `n` are cleaned up, or copies of `fill` (its `Copy()`) are added at the end; `fill` may be one of the List's own items | `out of memory` |
| `Fill` | `function Fill(ref this, T value)` | design note 113, **Implemented**: every item made a copy of `value` (the old items cleaned up); the length stays | |
| `ListOf` | `function ListOf<T>(unsigned long n, T value) -> List<T>` | design note 113, **Implemented**: a List of `n` copies of `value` (`ListOf(3, 0)` is `[0, 0, 0]`) | `out of memory` |

A `List` is not taken where a slice (`T[]`) is wanted: write `list.Items()` (the compiler does not turn one into the
other; design note 113 lists it as a language gap).

**Ordered collections** (design note 113, **Implemented** on all three targets). `SortedMap<K, V>` keeps its keys in
order by their `Compare` (any `core.Ordered` key: numbers, `char`, `string_view`, `string`, a struct with `Compare`), in a
balanced tree (an AA tree), so `Set`, `Get`, `Remove` and every range query take O(log n). It is walked with
**positions**: `First()` is the smallest key's, `Next(p)` the next larger key's, and `End()` (0) means "no key"; a
position stays good until its key is removed or the map is cleared (removing other keys does not move it). The bytes
of an empty one are all zero, so it can be a field of a struct that starts as zeros.

| Name | Signature | What it does | Panics |
|---|---|---|---|
| `SortedMap<K, V>` | `public struct SortedMap<K: Ordered, V>` | keys in order with a value each; `SortedMap<K, V>()` is empty | |
| `Length`, `Has` | `function Has(this, K key) -> bool` | key count; is the key there | |
| `Get`, `At` | `function Get(this, K key) -> ref V`; `At(ref this, ..)` to change | the value of a key | `the SortedMap has no such key` |
| `Set` | `function Set(ref this, own K key, own V value)` | adds or replaces (the old value is cleaned up) | `out of memory`; more than 4,294,967,295 keys |
| `Remove` | `function Remove(ref this, K key) -> bool` | removes and cleans up; `false` when missing | |
| `Clear` | `function Clear(ref this)` | removes everything; keeps the room | |
| `First`, `Last`, `End` | `function First(this) -> unsigned long` | the position of the smallest, the largest key; `End()` (0) when empty | |
| `Next`, `Prev` | `function Next(this, unsigned long at) -> unsigned long` | the position of the next larger (smaller) key, `End()` past the end | `this position of the SortedMap holds no key` |
| `AtOrAfter`, `After`, `AtOrBefore`, `Before` | `function AtOrAfter(this, K key) -> unsigned long` | range queries: the first key at or after `key` (C++'s lower_bound), after it (upper_bound), the last key at or before it, before it; `End()` when none | |
| `KeyAt`, `ValueAt` | `function KeyAt(this, unsigned long at) -> ref K`; `ValueAt(ref this, ..) -> ref V` | the key (to read) and value (to change) at a position | `this position of the SortedMap holds no key` |
| `Equals`, `Copy`, `AppendText` | `function Equals(this, SortedMap<K, V> other) -> bool` and so on | the same keys in order with equal values; a copy of each key and value; text `{key: value, ...}` in key order | |
| `CheckShape` | `function CheckShape(this) -> bool` | whether the tree keeps all its rules (levels, links, order, count): a check for tests | |
| `SortedSet<K>` | `public struct SortedSet<K: Ordered>` | keys in order (a SortedMap with nothing beside each key): `Add(own K key) -> bool` (true when new), `Has`, `Remove`, `Clear`, `Length`, the same positions and range queries, `KeyAt`, `==`, `Copy`, text `{a, b}` | as SortedMap |
| `PriorityQueue<T>` | `public struct PriorityQueue<T>` | a binary heap: `Push(own T)` and `Pop() -> T` in O(log n), `Peek() -> ref T` (the item Pop would give), `Length`, `Clear`; the **smallest** item by `<` comes out first; equal items in no promised order. Empty is all zeros. `PriorityQueue` and `PriorityQueueBy` in `okayscript script` too, with the same heap steps (equal items come out in the same order; design note 184) | `Pop on an empty PriorityQueue`, `Peek on an empty PriorityQueue` |
| `PriorityQueueBy<T>` | `public struct PriorityQueueBy<T>` with `constructor(own (T, T) => bool order)` | the same, in the order a function value gives: `order(a, b)` is true when `a` must come out before `b` (`(a, b) => a > b`: the largest first). Made by its constructor (a lambda that keeps nothing, a named function or an `own` lambda), so a struct field of this type is given one where the struct is made (OS2054 otherwise) | as PriorityQueue |

**More collections** (design note 118, **Implemented** on all three targets; in the prelude, no import):

| Name | Signature | What it does | Panics |
|---|---|---|---|
| `Set<T>` | `public struct Set<T>` | each value at most once, found by its hash (a `Map<T, bool>` underneath: the same hashing and `==`): `Add(own T value) -> bool` (true when new), `Has`, `Remove(T) -> bool`, `Length`, `IsEmpty`, `Clear`; walked by slot as a Map (`Slots`, `Filled`, `KeyAt`); `Equals`, `Copy`, text `{a, b}` in slot order. No order: `SortedSet<K>` keeps one | |
| `Deque<T>` | `public struct Deque<T>` | a queue open at both ends (a ring buffer, doubling when full): `PushFront`, `PushBack`, `PopFront`, `PopBack` in constant time, `Front`, `Back`, `At(i)` (to change; `Get(i)` to read) counted from the front, `Length`, `IsEmpty`, `Clear`. Empty is all zeros. In `okayscript script` too (design note 184; `At(i)` reads there) | `PopFront on an empty Deque` (and PopBack, Front, Back); `index out of bounds` |
| `StableSort`, `StableSortBy` | `function StableSortBy<F: (T, T) => bool>(ref this, F before)` on a `List<T>` | sorts keeping equal items in the order they had (a merge sort: runs of 16 by insertion, then merged through a buffer of n items; O(n log n) for every input). `Sort` and `SortBy` are faster and not stable | `out of memory` |
| `LowerBound`, `UpperBound` | `function LowerBound<T>(T[] a, T value) -> unsigned long` | on a slice sorted ascending by `<`: the first index whose item is not below `value` (above it, for UpperBound); `a.length` when there is none | |
| `BinarySearch` | `function BinarySearch<T>(T[] a, T value) -> long` | the first index of an item equal to `value`, or -1. An unsorted slice gives some answer, not a panic. The three in `okayscript script` too, on a list (`xs.Items()`, design note 184) | |
| `SwapItems` | `function SwapItems<T>(T[] a, unsigned long i, unsigned long j)` | swaps two items of a slice | `index out of bounds` |
| `Union`, `Intersection`, `Difference`, `SymmetricDifference` | `function Union(this, Set<T> other) -> Set<T>` on a `Set<T>` | design note 175, **Implemented**: a new Set with copies of the values of either set, of both, of this one and not `other`, of exactly one; both sets stay as they were | `out of memory` |
| `IsSubsetOf`, `IsDisjoint` | `function IsSubsetOf(this, Set<T> other) -> bool` on a `Set<T>` | design note 175, **Implemented**: every value is in `other` (the empty Set is a subset of every Set); no value is in both | |
| `LowerBoundBy`, `UpperBoundBy`, `BinarySearchBy` | `function LowerBoundBy<T, F: (T, T) => bool>(T[] a, T value, F before) -> unsigned long` | design note 175, **Implemented**: the three searches on a slice sorted by an order function (`before(x, y)` true when x comes first, as for `SortBy`); BinarySearchBy finds the first item neither before nor after `value`, or -1 | |

```okayscript run
Set<string_view> tags = Set<string_view>()
tags.Add("red")
tags.Add("blue")
print($"{tags.Add("red")} {tags.Length()} {tags.Has("blue")}")

Deque<int> line = Deque<int>()
line.PushBack(2)
line.PushBack(3)
line.PushFront(1)
print($"{line.PopFront()} {line.PopBack()} {line.Length()}")

long[6] sorted = [1, 3, 3, 5, 8, 13]
print($"{LowerBound(sorted[0..6], 3)} {UpperBound(sorted[0..6], 3)} {BinarySearch(sorted[0..6], 8)} {BinarySearch(sorted[0..6], 4)}")

List<string_view> words = List<string_view>()
foreach (w in ["pear", "fig", "kiwi", "date"]) {
    words.Push(w)
}
words.StableSortBy((a, b) => a.length < b.length)
print(words)

Set<int> odd = Set<int>()
Set<int> small = Set<int>()
foreach (v in [1, 3, 5, 7]) {
    odd.Add(v)
}
foreach (v in [1, 2, 3]) {
    small.Add(v)
}
print($"{odd.Intersection(small).Length()} {odd.Union(small).Length()} {small.Difference(odd).Has(2)} {small.IsSubsetOf(odd)}")
long[5] scores = [90, 75, 75, 60, 40]
print($"{LowerBoundBy(scores[0..5], 75, (a, b) => a > b)} {BinarySearchBy(scores[0..5], 60, (a, b) => a > b)}")
```

```output
false 2 true
1 3 1
1 3 4 -1
[fig, pear, kiwi, date]
2 5 true false
1 3
```


```okayscript run
SortedMap<string_view, int> stock = SortedMap<string_view, int>()
stock.Set("pear", 4)
stock.Set("apple", 9)
stock.Set("fig", 2)
print(stock)
for (unsigned long p = stock.AtOrAfter("b"); p != stock.End(); p = stock.Next(p)) {
    print($"{stock.KeyAt(p)}: {stock.ValueAt(p)}")
}
print(stock.KeyAt(stock.Before("fig")))
SortedSet<long> seen = SortedSet<long>()
seen.Add(30)
seen.Add(10)
print(seen.Add(30))
print(seen)

PriorityQueue<int> low = PriorityQueue<int>()
low.Push(5)
low.Push(1)
low.Push(3)
print(low.Pop())
PriorityQueueBy<string_view> longest = PriorityQueueBy<string_view>((a, b) => a.length > b.length)
longest.Push("ab")
longest.Push("abcd")
longest.Push("abc")
print(longest.Pop())

List<int> row = ListOf(3, 0)
row.Resize(5, 7)
print(row)
row.Fill(1)
print(row)
```

```output
{apple: 9, fig: 2, pear: 4}
fig: 2
pear: 4
apple
false
{10, 30}
1
abcd
[0, 0, 0, 7, 7]
[1, 1, 1, 1, 1]
```

**Queries** (round E6, design note 70): on a `List`, an array, a slice, a `Map` (a key and a value), text (its
characters), a range `(a..b)`, a struct with `Next() -> T?`, and `Iterate(start, step)` (start, step(start), ..., which
never ends: take `First(n)`). The compiler writes each query as one loop where it is used (no library function runs;
nothing is allocated until a step that makes a List, Map or string). Views: `Keep(f)`, `Convert(f)`, `Indexed()`,
`First(n)`, `After(n)`, `Reversed()` (first, on a List, array or slice), `Paired(other)`. Results: `Total()`,
`Total(f)`, `Combine(start, f)`, `CountOf()`, `CountOf(f)` (unsigned long), `Any(f)`, `All(f)`, `FindFirst(f)` (T?),
`IndexOf(v)` (unsigned long?), `Smallest()`, `Largest()`, `SmallestBy(key)`, `LargestBy(key)` (T?), `ToList()`,
`Sorted()`, `SortedBy(key)`, `Unique()` (List<T>), `Grouped(key)` (Map<K, List<T>>), `Joined(sep)` (string). Every step
with examples: [Arrays and Collections](Arrays-and-Collections#queries).

## okay.text (prelude)

File: `okayscript/okay/text.okay`. `string`, number parsing, UTF-16 and (round E5) the text tools and the formatting
that interpolation's format marks use. All three targets. The struct is `public struct string` (called `String` before
2026-12-04); a value is made with `string(...)` (`string s = string("a")`), or with interpolation (`$"x = {x}"`,
[Language Reference](Language-Reference#interpolated-strings)).

A `string` owns UTF-8 bytes on the heap and grows by doubling (at least 16 bytes). A `string_view` taken from it (`AsStr`,
`Slice`, or the string itself where a `string_view` is wanted, round E5) points into its bytes and is good only while
the `string` exists and is not changed. **The compiler checks that** (round E5, the view rule, OS2155 to OS2158:
[Memory Management](Memory-Management#views-of-strings)).

In `okayscript script` (since 2026-12-12, design note 221) `Length`, `Slice` (with the same two panics), `Reserve`,
`Append`, `Push`, `PushByte`, `AppendI64`, `AppendU64`, `AppendF64`, `AppendF32`, `AppendHex`, `AppendFixed` and `Clear`
work on a `string` variable, field, `ref` parameter or List item and give the same text; the marked appends,
`PadStart`, `AppendGeneral`, `AppendBytes` and `AppendUtf16` are programs only. A script's appends copy the text, so
they are slower than natively.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `string(s)` | `constructor(string_view s = "")` | a `string` holding a copy of `s`; `string()` is the empty text. The struct is `@zeroable` (round E4): its zero bytes are the empty text, so a struct with `string` fields can start as zeros (`T()`) | `out of memory` |
| `Length` | `function Length(this) -> unsigned long` | the number of bytes | |
| `Reserve` | `function Reserve(ref this, unsigned long need)` | room for at least `need` bytes | |
| `Append` | `function Append(ref this, string_view s)` | adds text | |
| `Push` | `function Push(ref this, char c)` | adds one character as UTF-8 | |
| `PushByte` | `function PushByte(ref this, unsigned char b)` | adds one byte (may make the text invalid UTF-8) | |
| `AppendI64`, `AppendU64` | `function AppendI64(ref this, long v)` | adds a whole number in decimal | |
| `AppendF64` | `function AppendF64(ref this, double v)` | adds the shortest text that reads back as `v` (as `print` shows it) | |
| `AppendF32` | `function AppendF32(ref this, float v)` | round E3: the same for a `float` | |
| `AppendHex` | `function AppendHex(ref this, unsigned long v, unsigned long digits = 0, bool upper = false)` | round E5: `v` in hex, at least `digits` digits (zeros before), `upper`: A-F (what `{v:x8}` calls) | |
| `AppendFixed` | `function AppendFixed(ref this, double v, unsigned long decimals)` | round E5: `v` with exactly `decimals` digits after the point (at most 30), rounded from the exact binary value with ties to the even digit, as C's `printf("%.*f")`; `nan`, `inf`, `-inf`; the sign of `-0.0` kept (what `{v:.2}` calls) | |
| `AppendLongMarked`, `AppendUnsignedMarked`, `AppendDoubleMarked` | `function AppendLongMarked(ref this, long v, unsigned long width, unsigned int marks)`; the double one also takes `long decimals` (-1: shortest) | round E5: what a hole with `+`, `0` or a width calls (`marks`: 1 a `+` on positive numbers, 2 zeros after the sign, 4 a float's own shortest digits) | |
| `PadStart` | `function PadStart(ref this, unsigned long from, unsigned long width)` | round E5: spaces before the text from byte `from` on, so it is at least `width` characters (UTF-8 characters, not bytes) | |
| `Copy`, `AppendText` | `function Copy(this) -> string` | round E3: a `string` with its own copy of the bytes; appends the text (string lists Equality, Hashing, Ordered, Copying and Text) | |
| `AppendBytes` | `unsafe function AppendBytes(ref this, ptr<unsigned char> p, unsigned long n)` | adds `n` bytes from `p` | |
| `AppendUtf16` (method) | `unsafe function AppendUtf16(ref this, ptr<unsigned short> p, unsigned long n)` | adds `n` UTF-16 code units as UTF-8; a lone surrogate becomes U+FFFD | |
| `AsStr` | `function AsStr(this) -> string_view` | the text as a `string_view` (points into the `string`) | |
| `Slice` | `function Slice(this, unsigned long from, unsigned long to) -> string_view` | bytes `from..to` as a `string_view` | panic if outside the text, or if `from` or `to` is inside a character |
| `Clear` | `function Clear(ref this)` | empties it; keeps the room | |
| `Equals` | `function Equals(this, string other) -> bool` | same bytes | |
| `Compare` | `function Compare(this, string other) -> int` | order by bytes (`StrCompare`); `string` is core.Ordered, so `<` `<=` `>` `>=` work on it and `List<string>.Sort()` sorts it (round E2) | |
| `Hash` | `function Hash(this) -> unsigned long` | `HashStr` of the bytes (so `Map<string, V>` works) | |
| `ParseI64` | `function ParseI64(string_view s, ref long out) -> bool` | an optional `+`/`-` and digits 0-9 into `out`; `false` (out unchanged) if not a number or it does not fit | |
| `ParseF64` | `function ParseF64(string_view s, ref double out) -> bool` | a decimal number (optional sign, digits, optional `.` and digits, optional `e`/`E` exponent) into `out`, correctly rounded (ties to even); `false` if not a number | |
| `ParseF64Status` | `function ParseF64Status(string_view s, ref double out) -> int` | `ParseF64` that says what it found: 0 in range, 1 not a number, 2 out of range (overflow to infinity, or a tiny inexact result) | |
| `ParseF32Status` | `function ParseF32Status(string_view s, ref float out) -> int` | the nearest float, as C's strtof reads it (ties to even, never rounded twice through a double), and what it found: 0 in range, 1 not a number, 2 out of range (overflow to infinity, or below the smallest normal float and not exact) | design note 87 |
| `AppendUtf16` (function) | `function AppendUtf16(ref List<unsigned short> out, string_view s) -> bool` | appends the UTF-16 units of `s` to `out`; `false` at the first invalid UTF-8 byte | |
| `ReadF64Prefix` | `function ReadF64Prefix(string_view s, ref double out, ref int status) -> unsigned long` | design note 94: C's `strtod` on the **start** of `s`: white space, then the longest number there (decimal, `inf`/`infinity`, `nan` or `nan(..)`, or hexadecimal `0x1.8p3`, any case, with a sign), correctly rounded; returns the bytes used (0 when there is no number: `out` 0). `status` 2 where strtod sets ERANGE, else 0. Checked against the C library | |
| `ReadF32Prefix` | `function ReadF32Prefix(string_view s, ref float out, ref int status) -> unsigned long` | design note 113, **Implemented**: the same for a `float` (C's `strtof`): the nearest float to the exact value in one rounding, for decimal and hexadecimal texts alike (never a double rounded again); `status` 2 on overflow or a tiny inexact result | |
| `ReadI64Prefix` | `function ReadI64Prefix(string_view s, ref long out, ref int status, unsigned int base = 10) -> unsigned long` | design note 113, **Implemented**: C23's `strtol` on the start of `s`: white space, a sign, the digits of `base` (2 to 36; `0-9`, then `a-z`/`A-Z`), `0x` allowed first in base 16 and `0b` in base 2; base 0 picks 16 after `0x`, 2 after `0b`, 8 after a `0`, else 10. Returns the bytes used (0: no digit, `out` 0). Too large: `out` is the largest (smallest) long, every digit still used, `status` 2. A base of 1 or above 36: nothing read, `status` 1 | |
| `ReadU64Prefix` | `function ReadU64Prefix(string_view s, ref unsigned long out, ref int status, unsigned int base = 10) -> unsigned long` | design note 113, **Implemented**: C23's `strtoull` the same way: past 64 bits `out` is 18446744073709551615 and `status` 2; as C says, a `-` negates in unsigned arithmetic (`"-1"` gives 18446744073709551615) | |

`ParseI64` and `ParseF64` take the whole text: spaces, `0x` prefixes, `inf` and `nan` are not numbers; `.5` and `5.`
are.

The `Read...Prefix` functions read a number at the start of a text and say how many bytes it used, for parsers that go
on from there:

```okayscript run
float f = 0.0
int status = 0
unsigned long used = ReadF32Prefix("  0.1f, rest", ref f, ref status)
print($"{f} {used} {status}")
long n = 0
used = ReadI64Prefix("-0x1Fz", ref n, ref status, 0)
print($"{n} {used} {status}")
used = ReadI64Prefix("99999999999999999999", ref n, ref status)
print($"{n} {used} {status}")
unsigned long u = 0
used = ReadU64Prefix("0b1011!", ref u, ref status, 2)
print($"{u} {used}")
```

```output
0.1 5 0
-31 5 0
9223372036854775807 20 2
11 6
```

**Text tools** (round E5, **Implemented**, design note 69). Each is a function of okay.text (`text.Trim(s)`) and a
method of `string_view` and `string` (`s.Trim()`). Views in, views out where no new bytes are needed (no heap); a new
`string` where the text changes. Spaces and letter case are ASCII only (no Unicode tables, CLAUDE.md rule 19a).
They cut text only at byte offsets they find themselves, so text that is not UTF-8 (a file's or a player's bytes)
never makes them panic; `s[a..b]` written by hand still asks both ends to start a character, and `ByteRange(s, a, b)`
cuts at any byte (design note 101). In `okayscript script` `s.ByteRange(a, b)`, `s.Compare(t)`, `s.IsValidUtf8()` and `s.Hash()` give the same answers (since 2026-12-12, design notes 215 and 216).

| Name | Signature | What it does |
|---|---|---|
| `Find`, `FindLast` | `function Find(string_view s, string_view t) -> long` | the byte offset of the first (last) `t`, or -1; an empty `t` is found at 0 (at the end) |
| `Contains`, `StartsWith`, `EndsWith` | `function Contains(string_view s, string_view t) -> bool` | whether `t` is in, at the start of, at the end of `s` |
| `CountOf` | `function CountOf(string_view s, string_view t) -> unsigned long` | how many `t` (not overlapping, from the start; an empty `t`: 0) |
| `Trim`, `TrimStart`, `TrimEnd` | `function Trim(string_view s) -> string_view` | without the spaces (space, tab, line feed, vertical tab, form feed, carriage return) at both ends, the start, the end |
| `Split` | `function Split(string_view s, string_view sep) -> Pieces` | the pieces between the separators, as views, in a `foreach`: `"a,,b"` gives `a`, (empty), `b`; no separator in `s`: `s` itself; an empty `s`: one empty piece; an empty `sep`: `s` |
| `Lines` | `function Lines(string_view s) -> Pieces` | the lines: split at `\n`, a `\r` before it dropped, no empty last line after a final `\n`; an empty `s` has none |
| `Pieces` | `public struct Pieces` with `Next(ref this) -> string_view?` | what Split and Lines give; `foreach` walks any struct with such a `Next` (round E5) |
| `Replace` | `function Replace(string_view s, string_view from, string_view to) -> string` | a new string with every `from` (not overlapping, from the start) made `to`; an empty `from` changes nothing |
| `Repeat` | `function Repeat(string_view s, unsigned long n) -> string` | `s` written `n` times |
| `AlignLeft`, `AlignRight`, `AlignCenter` | `function AlignLeft(string_view s, unsigned long width, char fill = ' ') -> string` | design note 184, **Implemented**: `s` in a field of `width` characters (characters, not bytes: UTF-8 text lines up too), filled with `fill` after it, before it, or on both sides (an odd one on the right): `AlignRight("42", 5, '0')` is `00042`; text as wide or wider comes back as it is. Also in `okayscript script` |
| `GroupDigits` | `function GroupDigits(long n, char separator = ',') -> string` | design note 184, **Implemented**: the digits in groups of three from the right: `GroupDigits(-1234567)` is `-1,234,567`, `GroupDigits(1000, '.')` is `1.000`. Also in `okayscript script` |
| `ToUpper`, `ToLower` | `function ToUpper(string_view s) -> string` | a new string with ASCII `a-z` made `A-Z` (or the other way); other bytes as they are |
| `ParseLong` | `function ParseLong(string_view s) -> long throws ParseError` | `ParseI64`'s form; `NotANumber` or `OutOfRange` |
| `ParseDouble` | `function ParseDouble(string_view s) -> double throws ParseError` | `ParseF64`'s form, correctly rounded; `OutOfRange` when it overflows or is tiny and not exact |
| `ParseHex` | `function ParseHex(string_view s) -> unsigned long throws ParseError` | hex digits `0-9 a-f A-F` (no `0x`); `OutOfRange` past 64 bits |
| `ParseDigits` | `function ParseDigits(string_view s) -> unsigned long throws ParseError` | only the digits `0-9` (at least one; no sign, space or point): the numbers of network protocols (2026-12-12); `OutOfRange` past 64 bits |
| `ParseError` | `public enum ParseError { NotANumber, OutOfRange }` | why a Parse function failed |
| `List<T>.Join` | in [okay.collections](#okaycollections-prelude) | the items with a separator between them |
| `CharCount` | `function CharCount(string_view s) -> unsigned long` | design note 118, **Implemented**: how many characters (what `foreach (c in s)` visits), not bytes; a broken UTF-8 piece counts as one U+FFFD |
| `IsValidUtf8` | `function IsValidUtf8(string_view s) -> bool` | design note 118, **Implemented**: is `s` whole UTF-8 (RFC 3629: no overlong forms, no surrogates, nothing above U+10FFFF, nothing cut short). Text the compiler made always is; text from a file or the system may not be |
| `Chars` | `function Chars(string_view s) -> List<char>` | design note 118, **Implemented**: the characters in a List, as `foreach` reads them (U+FFFD for a broken piece) |
| `IsDigit`, `IsLetter`, `IsLetterOrDigit`, `IsUpper`, `IsLower`, `IsHexDigit`, `IsSpace`, `IsControl`, `IsPunctuation`, `IsAscii` | `function IsDigit(char c) -> bool` | design note 118, **Implemented**: ASCII character classes, the sets of C's `<ctype.h>` in the "C" locale (10 digits, 52 letters, 22 hex digits, 6 spaces, 33 control characters, 32 punctuation marks); a character above 127 is in none of them (Unicode's tables are left out, CLAUDE.md rule 19a). They take a `char`: a byte `b` is `b as unsigned int as char` |
| `UpperChar`, `LowerChar` | `function UpperChar(char c) -> char` | design note 118, **Implemented**: an ASCII letter in the other case; any other character as it is |
| `DigitOf`, `HexDigitOf` | `function DigitOf(char c) -> int` | design note 118, **Implemented**: the value of a decimal (hex: `0-9 a-f A-F`) digit, or -1 |
| `HexEncode`, `HexDecode` | `function HexEncode(string_view bytes, bool upper = false) -> string`, `function HexDecode(string_view text, ref string out) -> bool` | design note 176, **Implemented**: each byte as two hex digits (RFC 4648 section 8); back from either case, false (and `out` unchanged) for an odd length or a non-digit |
| `PercentEncode`, `PercentDecode` | `function PercentEncode(string_view bytes, bool spaceAsPlus = false) -> string`, `function PercentDecode(string_view text, ref string out, bool plusIsSpace = false, bool keepBad = false) -> bool` | design note 176, **Implemented**: RFC 3986 percent-encoding, every byte but `A-Z a-z 0-9 - . _ ~` as `%XX` (upper-case digits); decoding is strict (a `%` without two hex digits gives false and leaves `out` unchanged), or with `keepBad = true` (fourth parameter, 2026-12-12, native and VM) such a `%` is kept as it is (WHATWG URL's percent-decode); `+` for a space only when asked (HTML forms) |

```okayscript run
import okay.collections
string_view line = " name = ship ; hp = 12 ; tags = a,b "
foreach (pair in line.Split(";")) {
    string_view p = pair.Trim()
    long eq = p.Find("=")
    print($"[{p[..eq as unsigned long].Trim()}] -> [{p[eq as unsigned long + 1..].Trim()}]")
}
List<string_view> tags = List<string_view>()
foreach (t in "a, b ,c".Split(",")) {
    tags.Push(t.Trim())
}
print(tags.Join("|"))
print("a-b-c".Replace("-", " + "))
string_view hp = "12"
long n = hp.ParseLong() catch -1
print($"{n + 1} {"x1".ParseLong() catch -1} {"ff".ParseHex() catch 0} {"MiXed".ToUpper()}")
```

```output
[name] -> [ship]
[hp] -> [12]
[tags] -> [a,b]
a|b|c
a + b + c
13 -1 255 MIXED
```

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

Characters (design note 118):

```okayscript run
import okay.text
string_view s = "naïve 42"
print($"{s.length} bytes, {s.CharCount()} characters, valid UTF-8: {s.IsValidUtf8()}")
long digits = 0
long letters = 0
foreach (c in s) {
    if (text.IsDigit(c)) { digits++ }
    if (text.IsLetter(c)) { letters++ }
}
print($"{digits} digits, {letters} ASCII letters")
print($"{text.UpperChar('q')} {text.HexDigitOf('f')} {text.DigitOf('x')}")
List<char> cs = s.Chars()
print(cs[2] as unsigned int)
print($"{text.HexEncode("Ok!")} {text.PercentEncode("a b/ü")}")
string back = string("")
print($"{text.PercentDecode("a%20b%2F%C3%BC", ref back)} {back} {text.PercentDecode("100%", ref back)}")
```

```output
9 bytes, 8 characters, valid UTF-8: true
2 digits, 4 ASCII letters
Q 15 -1
239
4f6b21 a%20b%2F%C3%BC
true a b/ü false
```

## okay.hash

File: `okayscript/okay/hash.okay` (round E5, **Implemented**, all three targets; loaded by the prelude). The one home
of the hash functions: what `x.Hash()` and `Map` keys use (moved here from okay.collections), and the hashes files and
other programs compare with. Before E5 four modules had a copy of FNV-1a of their own; they call this one now.

| Name | Signature | What it does |
|---|---|---|
| `HashU64` | `function HashU64(unsigned long x) -> unsigned long` | mixes 64 bits (shifts, xors, two odd multiplications; a bijection): `Hash(x)` of whole numbers, bools, chars, plain enums |
| `HashStr` | `function HashStr(string_view s) -> unsigned long` | the bytes of a `string_view`, folded in one at a time and mixed: `Hash(s)` |
| `HashF64`, `HashF32` | `function HashF64(double x) -> unsigned long` | a float's bits mixed; 0.0 and -0.0 (which are `==`) hash the same |
| `Fnv1a` | `function Fnv1a(string_view s) -> unsigned long` | 64-bit FNV-1a (Fowler, Noll and Vo's published offset basis and prime); a `string` is taken too (its view) |
| `Fnv1aBytes` | `function Fnv1aBytes(unsigned char[] bytes, unsigned long h = FNV_OFFSET) -> unsigned long` | FNV-1a over the bytes, going on from `h` (round E8: a slice, safe; it took a pointer and a count in `unsafe` code) |
| `FNV_OFFSET`, `FNV_PRIME` | `public const unsigned long` | 14695981039346656037 and 1099511628211 |
| `Mix` | `function Mix(unsigned long z) -> unsigned long` | the SplitMix64 finalizer of `z` plus its golden step: every input bit spreads over the output (engine.core.rng forks with it) |

```okayscript run
import okay.hash
string name = string("foobar")
print(hash.Fnv1a(name))
print($"{hash.Fnv1a(""):x} {hash.Mix(0):x}")
```

```output
9625390261332436968
cbf29ce484222325 e220a8397b1dcdaf
```

## okay.checksum

File: `okayscript/okay/checksum.okay`; `import okay.checksum`. **Implemented** (design note 120) on all three targets.
CRC-32 and Adler-32, moved here from `engine.core.checksum` (the port of the engine's C++ ones; that module keeps
only its C interface on top of this one, and `checksum_compare` still checks both against the C++; FLAC's CRC-8 and
CRC-16 are in [okay.audio.flac](#okayaudioflac)).
A module of its own rather than okay.hash, which is in every program: the CRC table would add 1 KB to each. **Not for
secrets**: anyone can make two inputs with the same checksum.

| Name | Signature | What it does |
|---|---|---|
| `Crc32` | `function Crc32(unsigned char[] bytes, unsigned int crc = 0) -> unsigned int` | CRC-32 of ISO 3309 / ITU-T V.42 (reflected polynomial `0xEDB88320`, bits flipped at the start and end: what PNG, gzip and ZIP carry); `crc` is an earlier result to go on from |
| `Crc32Str` | `function Crc32Str(string_view s, unsigned int crc = 0) -> unsigned int` | the same over a text's bytes |
| `Adler32` | `function Adler32(unsigned char[] bytes, unsigned int adler = 1) -> unsigned int` | Adler-32 of RFC 1950 section 8.2 (zlib's); `adler` an earlier result (1 to start) |
| `Adler32Str` | `function Adler32Str(string_view s, unsigned int adler = 1) -> unsigned int` | the same over a text's bytes |

```okayscript run
import okay.checksum
print($"{checksum.Crc32Str("123456789"):x}")
print($"{checksum.Crc32Str("6789", checksum.Crc32Str("12345")):x}")
print($"{checksum.Adler32Str("Wikipedia"):x}")
```

```output
cbf43926
cbf43926
11e60398
```

## okay.base64

File: `okayscript/okay/base64.okay`; `import okay.base64`. **Implemented** (design note 120) on all three targets.
Base64 of RFC 4648: the standard alphabet with `=` padding (section 4), the URL and file name alphabet (`-` and `_`,
section 5) and text without padding (section 3.2). Moved here from `engine.core.base64` (the port of the engine's
`okay::base64`; that module keeps only its C interface, and `base64_compare` still checks every function against the
C++). `EncodeText` and `DecodeText` work on whole texts; the slice functions write into a buffer the caller gives. In `okayscript script` (since 2026-12-12, design note 228) `STANDARD`, `URL`, `Value`, `Chars`, `EncodedLength`,
`DecodedLimit`, `EncodeText` and `DecodeText` give the same answers; the slice functions are programs only.

| Name | Signature | What it does | Panics |
|---|---|---|---|
| `STANDARD`, `URL` | `public const int` | the two alphabets (0 and 1) | |
| `EncodeText` | `function EncodeText(string_view bytes, int alphabet = STANDARD, bool pad = true) -> string` | the Base64 text of the bytes | |
| `DecodeText` | `function DecodeText(string_view text, ref string out, int alphabet = STANDARD, bool pad = true) -> bool` | the bytes back, strictly (`DecodePadded`'s or `DecodeUnpadded`'s rules; no spaces or line breaks); `false` and `out` unchanged on broken text | |
| `EncodedLength` | `function EncodedLength(unsigned long n, bool pad) -> unsigned long` | how many characters `n` bytes make | |
| `Encode` | `function Encode(unsigned char[] bytes, unsigned char[] out, int alphabet = STANDARD, bool pad = true) -> unsigned long` | writes the text into `out`; the count | `out` too small |
| `DecodedLimit` | `function DecodedLimit(unsigned long n) -> unsigned long` | the most bytes a decoder writes for `n` characters | |
| `DecodeLenient` | `function DecodeLenient(unsigned char[] text, unsigned char[] out, int alphabet = STANDARD) -> unsigned long` | decodes, skipping every character outside the alphabet; the count | `out` smaller than `DecodedLimit` |
| `DecodePadded` | `function DecodePadded(unsigned char[] text, unsigned char[] out, ref unsigned long written, int alphabet = STANDARD) -> bool` | strict: alphabet characters, at most two `=` at the end, a length that is a multiple of 4 | as above |
| `DecodeUnpadded` | `function DecodeUnpadded(unsigned char[] text, unsigned char[] out, ref unsigned long written, int alphabet = URL) -> bool` | strict without `=`: a length not 1 more than a multiple of 4, the last character's unused bits zero | `out` too small |
| `Value`, `Chars` | `function Value(unsigned char c, int alphabet) -> int` | a character's value 0 to 63 (or -1); the 64 characters of an alphabet | |

```okayscript run
import okay.base64
string text = base64.EncodeText("foobar!")
print(text.AsStr())
print(base64.EncodeText("foobar!", base64.URL, false).AsStr())
string back = string()
print($"{base64.DecodeText(text.AsStr(), ref back)} {back.AsStr()}")
print(base64.DecodeText("Zm9v YmFy", ref back))
```

```output
Zm9vYmFyIQ==
Zm9vYmFyIQ
true foobar!
false
```

## okay.regex

File: `okayscript/okay/regex.okay`; `import okay.regex`. **Implemented** (design note 121) on all three targets.
Regular expressions, matched in time that grows only with the text's length times the pattern's size, never more:
there is no backtracking, so a pattern such as `(a*)*b` on a long text of a's takes one pass instead of running for
ever. Compile a pattern once, then use it on any number of texts.

**Syntax.** A character stands for itself. `.` is any character but a newline. `[abc]`, `[a-z]`, `[^...]` are classes
(a `]` first, or a `-` first or last, is itself; `\d \w \s` and the escapes work inside). `\d` is a digit, `\w` a
letter, digit or `_`, `\s` a space, tab, newline, `\r`, `\f` or `\v`; `\D \W \S` are everything else. `^` and `$` are the
start and the end of the text (not of each line); `\b` and `\B` a word boundary and not one. `( )` is a numbered group
(numbered by its `(` from 1; group 0 is the whole match), `(?: )` a group with no number, `|` either side. `*`, `+`,
`?`, `{n}`, `{n,}`, `{n,m}` repeat what is before them as often as possible (greedy), and with a `?` after them (`*?`,
`{2,5}?`) as seldom as possible (lazy). Escapes: `\n \t \r \f \v`, `\xHH` (00 to 7F), and a backslash before any ASCII
character that is not a letter or digit gives that character (`\.`, `\\`, `\{`). In OkayScript text the backslash
itself is written `\\`: the pattern `\d+` is `"\\d+"`.

**Which match.** The leftmost; among matches that start there, the one a backtracking matcher would find first (the
earlier side of `|`, the longer choice of a greedy repeat, the shorter of a lazy one). A group inside a repeat keeps
what its last turn matched; a group that took no part has no text.

**Text.** UTF-8: `.`, a negated class and `\D \W \S` take a whole character, and a character outside ASCII in the
pattern is matched whole. Classes hold ASCII only, and `\w` is ASCII's word characters (no Unicode tables, rule 19a).
Positions are bytes from 0.

**Not there, and refused with an error:** back-references (`\1`) and look-arounds (`(?=`, `(?<=`), which no
linear-time matcher can do; named groups; flags such as case-insensitive matching. **Limits:** a pattern of at most
16,384 bytes, counts up to 1,000, groups nested up to 256 deep, and at most 20,000 program steps once the counts are
written out (`(a{1000}){1000}` is refused).

| Name | Signature | What it does |
|---|---|---|
| `Compile` | `function Compile(string_view pattern) -> Regex throws PatternError` | the pattern compiled; a mistake throws `PatternError` with the byte where it is (from 0) and the reason |
| `PatternError` | `enum PatternError { Invalid(unsigned long at, string_view reason) }` | what `Compile` throws |
| `Describe` | `function Describe(PatternError e) -> string` | `"at byte 2: a quantifier cannot follow another quantifier (put the first in a group)"` |
| `Regex.Groups` | `function Groups(this) -> unsigned long` | how many numbered groups the pattern has |
| `Regex.Match` | `function Match(this, string_view text) -> bool` | whether the whole text matches |
| `Regex.MatchCaptures` | `function MatchCaptures(this, string_view text, ref Captures c) -> bool` | the same, and the groups in `c` (unchanged when it does not match) |
| `Regex.Contains` | `function Contains(this, string_view text) -> bool` | whether it matches anywhere in the text |
| `Regex.Find` | `function Find(this, string_view text, ref Captures c) -> bool` | the first match: `true` and its groups in `c`, or `false` (`c` unchanged) |
| `Regex.FindFrom` | `function FindFrom(this, string_view text, unsigned long from, ref Captures c) -> bool` | the first match starting at byte `from` or later (`^` and `\b` still see the whole text) |
| `Regex.FindAll` | `function FindAll(this, string_view text) -> List<Captures>` | every match, left to right, none overlapping; an empty match right where the one before ended is passed over (`a*` in `"baaac"` gives 0..0, 1..4, 5..5) |
| `Regex.Replace` | `function Replace(this, string_view text, string_view with) -> string` | the text with every match replaced by `with`, where `$0` to `$9` and `${n}` are group n's text (empty for a group that took no part or does not exist), `$$` is one `$`, and any other `$` is itself |
| `Regex.ReplaceFirst` | `function ReplaceFirst(this, string_view text, string_view with) -> string` | the same with only the first match replaced |
| `Captures` | `struct Captures`, `Captures()` | the groups of one match |
| `Captures.Count` | `function Count(this) -> unsigned long` | the pattern's groups + 1 (group 0), or 0 before a match |
| `Captures.Found` | `function Found(this, unsigned long g) -> bool` | whether group g took part |
| `Captures.Start`, `End` | `function Start(this, unsigned long g) -> long` | where group g starts, and the byte after its end; -1 for a group that took no part |
| `Captures.Text` | `function Text(this, string_view text, unsigned long g) -> string_view` | group g's text, cut from the text that was searched (`""` for a group that took no part) |
| `kMaxPattern`, `kMaxSteps`, `kMaxCount`, `kMaxDepth`, `kMaxGroups` | `public const` | the limits: 16384 bytes, 20000 steps, 1000, 256, 1000 groups |

```okayscript run
import okay.regex

try {
    regex.Regex mail = try regex.Compile("(\\w+)@(\\w+)\\.com")
    string_view text = "write to bob@site.com or amy@home.com"
    regex.Captures c = regex.Captures()
    if (mail.Find(text, ref c)) {
        print($"{c.Text(text, 0)} at {c.Start(0)}: user {c.Text(text, 1)}, host {c.Text(text, 2)}")
    }
    List<regex.Captures> all = mail.FindAll(text)
    print(all.Length())
    print(mail.Replace(text, "$1 (at $2)").AsStr())

    regex.Regex date = try regex.Compile("\\d{4}-\\d{2}-\\d{2}")
    print($"{date.Match("2026-12-09")} {date.Match("2026-12-9")}")

    regex.Regex lazy = try regex.Compile("<.+?>")
    print(lazy.Replace("<b>bold</b>", "").AsStr())

    regex.Regex slow = try regex.Compile("(a*)*b")
    string many = string("")
    for (int i = 0; i < 100000; i++) {
        many.Append("a")
    }
    print(slow.Contains(many.AsStr()))

    regex.Regex bad = try regex.Compile("a**")
} catch (regex.PatternError e) {
    print(regex.Describe(e).AsStr())
}
```

```output
bob@site.com at 9: user bob, host site
2
write to bob (at site) or amy (at home)
true false
bold
false
at byte 2: a quantifier cannot follow another quantifier (put the first in a group)
```

## okay.csv

File: `okayscript/okay/csv.okay`; `import okay.csv`. **Implemented** on all three targets (design note 173; tracker row
L-92). Comma-separated values as RFC 4180 (section 2) defines them: records end with CRLF (a lone LF or CR is read too,
and the last record may have none); a field holding the separator, a quote, CR or LF is in double quotes, with a quote
inside written twice. Another ASCII separator can be given (`';'`, `'\t'`). Reading is strict where RFC 4180 is: a
quote inside an unquoted field, text after a closing quote and a quoted field that never closes are a `ReadError` with
the line and column. A UTF-8 byte order mark at the start is skipped. Fields are bytes (UTF-8 passes through).
Records may have different numbers of fields: `Read` keeps what is there.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Read` | `function Read(string_view text, char separator = ',') -> List<List<string>> throws ReadError` | every record, each a list of its fields; an empty text has none, and an empty line is a record with one empty field | `ReadError`; a separator that is not ASCII, or is `"`, CR or LF, panics |
| `Write` | `function Write(List<List<string>> rows, char separator = ',') -> string` | every record with CRLF after it; `Read` gives the same records back | |
| `AppendRow`, `AppendField` | `function AppendRow(ref string out, List<string> fields, char separator = ',')` | one record (with its CRLF), one field (quoted when it must be) | |
| `ReadError`, `Describe` | `enum ReadError { Invalid(long line, long column, string_view reason) }` | "line L, column C: reason" (columns in bytes, from 1) | |

```okayscript run
import okay.csv

try {
    var rows = try csv.Read("name,score\r\n\"Smith, J\",10\r\n")
    print($"{rows.Length()} records; {rows.Get(1).Get(0)} has {rows.Get(1).Get(1)}")
    List<string> extra = List<string>()
    extra.Push(string("say \"hi\""))
    extra.Push(string("7"))
    rows.Push(extra)
    print(csv.Write(rows).Length())
    var broken = try csv.Read("ok\n\"a\"x")
    print(broken.Length())
} catch (csv.ReadError e) {
    print(csv.Describe(e))
}
```

```output
2 records; Smith, J has 10
43
line 2, column 4: text after a closing quote
```

## okay.ini

File: `okayscript/okay/ini.okay`; `import okay.ini`. **Implemented** on all three targets (design note 173; tracker row
L-92). INI settings files. INI has no standard; these are the rules: a line is blank, a comment (first character `;` or
`#`), a section header `[name]`, or `key = value`; spaces and tabs around names, keys and values are dropped; a value in
double quotes keeps them, with `\"`, `\\`, `\n` and `\r` inside; keys before the first header are in the section `""`;
names are compared exactly (case counts); a key given twice keeps its last value, a section given twice is one
section; CRLF or LF; a byte order mark is skipped. A `;` after a value is part of the value (only a whole line is a
comment). Any other line is a `ReadError` with its line number.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Read` | `function Read(string_view text) -> Ini throws ReadError` | the sections and keys of the text, in the order they first appear | `ReadError` |
| `Ini` | `public struct Ini`, `Ini()` | settings: `Get(section, key, def = "") -> string`, `Has(section, key) -> bool`, `Set(section, key, value)` (made when missing), `Remove(section, key) -> bool`, `Sections() -> List<string>`, `Keys(section) -> List<string>` | |
| `Write` | `function Write(this) -> string` on an `Ini` | the text in the same order, one `key = value` a line, values quoted when they must be; `Read` of it gives the same settings | |
| `ReadError`, `Describe` | `enum ReadError { Invalid(long line, string_view reason) }` | "line L: reason" | |

```okayscript run
import okay.ini

try {
    var cfg = try ini.Read("; my game\n[video]\nwidth = 1280\ntitle = \"  Okay \"\n[audio]\nvolume=0.8\n")
    print($"{cfg.Get("video", "width")} [{cfg.Get("video", "title")}] {cfg.Get("audio", "mute", "no")}")
    cfg.Set("audio", "volume", "1")
    print(cfg.Write())
    var bad = try ini.Read("[video\n")
    print(bad.Sections().Length())
} catch (ini.ReadError e) {
    print(ini.Describe(e))
}
```

```output
1280 [  Okay ] no
[video]
width = 1280
title = "  Okay "

[audio]
volume = 1

line 1: a section header without its closing ']'
```

## okay.toml

File: `okayscript/okay/toml.okay`; `import okay.toml`. **Implemented** on all three targets (design note 181; tracker
row L-92). TOML 1.0.0 documents (toml.io/en/v1.0.0), read into a `dynamic` map ([okay.dynamic](#okaydynamic)): tables
are maps that keep their keys in the order written, arrays and arrays of tables are lists, strings are text, integers
`long`, floats `double` (`inf` and `nan` too), booleans `bool`. The four date and time types are kept as the text
written (after checking it is one of TOML's forms, the day inside its month): `dynamic` has no date kind, and
[okay.time](#okaytime)'s `ParseIso` reads the offset form. Every rule of the specification that makes a document
invalid is a `ReadError` with its line and column (from 1; columns in bytes): a key or table defined twice, a
`[table]` for a table that dotted keys made, dotted keys adding to a `[table]`'s table, anything added to an inline
table or to an array written as a value, an integer with a leading zero or past a `long`, an underscore not between
digits, an unknown escape, a control character in a string or comment, a lone CR, text that is not UTF-8. A byte
order mark at the start is skipped; the line breaks inside multi-line strings are given as LF; a float that overflows
a double is a mistake.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Read` | `function Read(string_view text) -> dynamic throws ReadError` | the document as a map | `ReadError` |
| `ReadError`, `Describe` | `enum ReadError { Invalid(long line, long column, string_view reason) }` | "line L, column C: reason" | |
| `Write` | `function Write(dynamic doc) -> string throws WriteError` | design note 185, **Implemented**: the map as TOML text that `Read` gives back the same: each table's plain keys first, then its `[tables]` and `[[arrays of tables]]` (a list of maps) in key order; values inside arrays inline (`[1, 2]`, `{ x = 1 }`); keys bare when they can be, else quoted; text with TOML's escapes; doubles as their shortest text (`inf`, `-inf`, `nan`). Dates, which Read keeps as text, are written as text | `WriteError` |
| `WriteError`, `DescribeWriteError` | `enum WriteError { NotATable, HasNull }` | not a map; a null in it (TOML has no null) | |

```okayscript run
import okay.toml

try {
    dynamic cfg = try toml.Read("title = \"Okay\"\n[window]\nsize = [1280, 720]\nvsync = true\n[[levels]]\nname = \"cave\"\n[[levels]]\nname = \"sky\"\n")
    print(cfg)
    print(cfg["window"]["size"][0] as long)
    dynamic bad = try toml.Read("a = 1\na = 2\n")
} catch (toml.ReadError e) {
    print(toml.Describe(e))
}
```

```output
{"title":"Okay","window":{"size":[1280,720],"vsync":true},"levels":[{"name":"cave"},{"name":"sky"}]}
1280
line 2, column 1: the key is defined twice
```

```okayscript run
import okay.toml

dynamic save = DynamicMap()
save.Set("player", FromText("Ann"))
save.Set("level", FromLong(3))
dynamic pos = DynamicMap()
pos.Set("x", FromDouble(1.5))
pos.Set("y", FromDouble(-2.0))
save.Set("position", pos)
print(toml.Write(save) catch string("not written"))
```

```output
player = "Ann"
level = 3

[position]
x = 1.5
y = -2.0

```

## okay.xml

File: `okayscript/okay/xml.okay`; `import okay.xml`. **Implemented** on all three targets (design note 185; tracker
row L-92). XML 1.0 documents read as the specification (Fifth Edition) says a well-formed document is, **without a
DTD**: elements, attributes, text, CDATA sections, comments and processing instructions (`Read` passes them over; a
`Pull` gives them), the five predefined entities and character references. Line ends are given as LF; attribute values are normalized (each space,
tab and line end a space). Only UTF-8 is read (an encoding declaration naming another is refused). A DOCTYPE is refused,
so no entity of a document's own is expanded and nothing is fetched from outside. Every rule that makes a document not
well-formed is a `ReadError` with its line and column (columns in bytes): an end tag that does not match, an attribute
given twice or without quotes, `<` in an attribute value, an undeclared entity, a reference to a character XML does
not allow, `]]>` in text, `--` in a comment, a second root, text after the root, a character no XML text or name may
have. Names are compared exactly (no namespace processing: `r:x` is a name). Nesting is at most 512 deep.

**Writing** (2026-12-12, **Implemented**, three targets, `run/xml_write`): a `Document()` built with `AddElement`,
`AddText` and `SetAttribute` (or one `Read` gave) is written back by `Write`, escaped so that `Read` gives the same names,
attributes and text back; what XML cannot hold (a name that is not an XML Name, a character XML does not allow, a second
root) is refused instead of written. Not here: a DTD, other encodings than UTF-8, namespaces.

The document is a tree of numbered nodes (`long`), elements and text; a number the document does not have is a panic.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Read` | `function Read(string_view text) -> Document throws ReadError` | the document | `ReadError` |
| `Root`, `Count` | `function Root(this) -> long` | the root element's number; how many nodes | |
| `IsElement`, `IsText` | `function IsElement(this, long node) -> bool` | what a node is | `xml: no such node in this document` |
| `Name`, `Parent` | `function Name(this, long node) -> string` | an element's name (`""` for text); the element a node is in (-1 for the root) | as above |
| `Children`, `Elements`, `First` | `function Elements(this, long node, string_view name = "") -> List<long>` | every node inside an element in order; only its elements (only those named `name`); the first element named `name` or -1 | as above |
| `Text` | `function Text(this, long node) -> string` | a text node's text, or all the text inside an element, in order | as above |
| `HasAttribute`, `Attribute`, `AttributeNames` | `function Attribute(this, long node, string_view name, string_view def = "") -> string` | an element's attribute (or `def`), whether it has one, their names in order | as above |
| `ReadError`, `Describe` | `enum ReadError { Invalid(long line, long column, string_view reason), Unreadable(os.IoError error) }` | "line L, column C: reason"; "the input could not be read: E" (a Pull's Source failed) | |
| `Document` | `public constructor()` | an empty document (no root) to build | |
| `AddElement` | `function AddElement(ref this, long parent, string_view name) -> long` | a new element as the last child of `parent`, or the root when `parent` is -1; its number | -1 (nothing added): not an XML Name, `parent` is text, a second root |
| `AddText` | `function AddText(ref this, long parent, string_view text) -> bool` | text as the last child of an element (joined to text already last there) | `false`: `parent` is text; not UTF-8, or a character XML does not allow |
| `SetAttribute` | `function SetAttribute(ref this, long node, string_view name, string_view value) -> bool` | sets an attribute (a new one goes after the others) | `false`: not an element, not an XML Name, a character XML does not allow |
| `Write` | `function Write(this, string_view indent = "") -> string` | the document as XML text with the declaration `<?xml version="1.0" encoding="UTF-8"?>`; with `indent`, an element that holds only elements puts each on its own indented line (text is never changed); `<name/>` for an empty element; `&amp;` `&lt;` `&gt;` in text, also `&quot;` `&#9;` `&#10;` in attribute values, and `&#13;` for CR, so `Read` gives them back exactly | |
| `IsValidName` | `function IsValidName(string_view name) -> bool` | whether a text is an XML Name (productions [4], [5]) | |
| `Escape`, `EscapeAttribute` | `function Escape(string_view s) -> string` | text escaped as character data, or for a double-quoted attribute value | |

**The pull reader** (2026-12-12, **Implemented**, tests `run/xml_pull_*`): `Pull` reads a document one event at a time
instead of as a tree, so a file of many gigabytes (an OpenStreetMap `.osm` file) is read element by element in bounded
memory. `Read` is built on it, so both apply the same rules with the same code: a document `Read` refuses gives the same
`ReadError`, line and column from a `Pull`. A `Pull` reads a text given whole in place (`PullOf`), or takes the document
in pieces from an `okay.io` `Reader` (`PullReader`) or from a `Source` of your own (`PullSource`), whose `More` may hand
over any number of bytes at a time (tags, references and UTF-8 characters cut between pieces are fine). From pieces it
keeps one buffer, takes 64 KiB at a time and drops what it has read, so the buffer stays near 64 to 128 KiB (65542
bytes measured over a 24 MB file); one name or reference longer than that grows it to fit (no fixed limit). What an
event gives (its text, its attributes) is held besides, so one text of 1 GB takes 1 GB. A text given whole is checked to
be UTF-8 first (a line that is not is the error, as for `Read`, even after an error of another kind); pieces are checked
as they come, so an earlier error of another kind is given first, after the events before it.

`Next` gives an `Event`: `StartElement`, `EndElement`, `Text` (character data up to the next markup, references put in,
line ends as LF), `CData` (a section of its own), `Comment`, `ProcessingInstruction` (target in `Name`, data after the
spaces in `Text`), then `EndDocument` (again on every later call). `<a/>` gives a start and an end at the same place.
The XML declaration and the spaces around the root give no events. What `Name`, `Text` and the attribute methods give
is valid until the next `Next` (the compiler refuses a view read after it; copy with `string(..)` to keep it).

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `PullOf` | `function PullOf(string_view text) -> Pull` | a reader of a text given whole (it looks into `text`) | |
| `PullReader` | `function PullReader(own io.Reader reader) -> Pull` | a reader of what the Reader reads (closed with the Pull) | |
| `PullSource`, `Source` | `function PullSource(own Source source) -> Pull`; `interface Source { function More(ref this, ref string out, unsigned long most) -> unsigned long throws os.IoError }` | a reader of a Source: `More` adds 1 to `most` bytes to `out` and gives how many, 0 at the end | |
| `Next` | `function Next(ref this) -> Event throws ReadError` | the next event | `ReadError` as `Read`; `Unreadable` when the Source throws |
| `Name`, `Text` | `function Name(this) -> string_view` | the event's element name or instruction target; its text | |
| `AttributeCount`, `AttributeName`, `AttributeValue` | `function AttributeValue(this, unsigned long k) -> string_view` | a StartElement's attributes in the order written (0 for other events) | `xml: no such attribute in this start tag` past the count |
| `Attribute`, `HasAttribute` | `function Attribute(this, string_view key, string_view def = "") -> string_view` | an attribute by name, or `def` | |
| `Depth`, `Line`, `Column` | `function Depth(this) -> long` | the elements open around the event (an element's start and end count it: the root is 1); the place of its first byte (from 1, columns in bytes) | |
| `SkipSpaceText`, `SkipComments`, `SkipInstructions` | `function SkipSpaceText(ref this, bool on)` | leave out Text of only spaces and line ends, comments, processing instructions (still checked) | |
| `BufferPeak` | `function BufferPeak(this) -> unsigned long` | the most bytes the buffer has held (0 for a text given whole) | |

```okayscript run
import okay.xml

var page = xml.Document()
long html = page.AddElement(-1, "ul")
foreach (name in ["fish & chips", "<tea>"]) {
    long item = page.AddElement(html, "li")
    page.SetAttribute(item, "class", "menu")
    page.AddText(item, name)
}
print(page.Write("  "))
print(page.AddElement(html, "not a name"))
```

```output
<?xml version="1.0" encoding="UTF-8"?>
<ul>
  <li class="menu">fish &amp; chips</li>
  <li class="menu">&lt;tea&gt;</li>
</ul>

-1
```

```okayscript run
import okay.xml

var r = xml.PullOf("<osm><node id=\"1\" lat=\"51.5\"><tag k=\"name\" v=\"A &amp; B\"/></node><way id=\"2\"><nd ref=\"1\"/></way></osm>")
try {
    while (true) {
        xml.Event e = try r.Next()
        if (e == xml.Event.EndDocument) {
            break
        }
        if (e == xml.Event.StartElement) {
            print($"{r.Depth()} {r.Name()} {r.AttributeCount()} {r.Attribute("v", "-")}")
        }
    }
    var bad = xml.PullOf("<a>\n<b></a>")
    while (try bad.Next() != xml.Event.EndDocument) {
    }
} catch (xml.ReadError e) {
    print(xml.Describe(e))
}
```

```output
1 osm 0 -
2 node 2 -
3 tag 2 A & B
2 way 1 -
3 nd 1 -
line 2, column 6: the end tag's name is not the start tag's
```

```okayscript run
import okay.xml

try {
    xml.Document d = try xml.Read("<level name=\"cave\"><tile x=\"1\">rock</tile><tile x=\"2\">water &amp; ice</tile></level>")
    long root = d.Root()
    print(d.Attribute(root, "name"))
    foreach (t in d.Elements(root, "tile")) {
        print($"{d.Attribute(t, "x")}: {d.Text(t)}")
    }
    xml.Document bad = try xml.Read("<a><b></a>")
} catch (xml.ReadError e) {
    print(xml.Describe(e))
}
```

```output
cave
1: rock
2: water & ice
line 1, column 9: the end tag's name is not the start tag's
```

## okay.log

File: `okayscript/okay/log.okay`; `import okay.log`. **Implemented** on all three targets (design note 174; tracker row
L-102). A `Logger` writes one line per message, `LEVEL message` (after the UTC time to the millisecond when asked), to
standard error unless told otherwise, and drops messages below its level. Each line is one write call, so lines from
several threads do not mix. Game scripts keep the engine's `Okay.log`.

| Name | Signature | What it does |
|---|---|---|
| `Level` | `enum Level { Debug, Info, Warning, Error }` | the levels, lowest first; `LevelName(level)` is the word a line starts with |
| `Logger` | `public struct Logger`, `Logger(Level lowest = Level.Info)` | a logger writing `lowest` and above to standard error, without times |
| `SetLevel`, `WithTimes`, `ToStdout` | `function WithTimes(ref this, bool on = true)` | change the lowest level; start lines with `2026-12-10T16:05:09.042Z`; write to standard output instead |
| `Debug`, `Info`, `Warning`, `Error`, `Log` | `function Warning(this, string_view message)` | write a message at that level (`Log(level, message)` for any) |
| `Enabled`, `Line` | `function Line(this, Level level, string_view message) -> string` | whether a level is written; the line a message gives (with its line break) |
| `AppendTime` | `function AppendTime(ref string out, long ns)` | `ns` nanoseconds after 1970 as ISO 8601 UTC with milliseconds |
| `ToFile` | `function ToFile(ref this, string_view file, long rotateAtBytes = 0, long keepFiles = 5)` | design note 181, **Implemented**: write to a file instead (lines added at its end, the file made when missing); with `rotateAtBytes` above 0, a line that would take the file past that size first moves it to `file.1` (`file.1` to `file.2` and so on; the oldest past `keepFiles` is removed). A file that cannot be written does not stop the program: the line goes to standard error after a note saying why. `ToFile("")` goes back to the stream. Not in `okayscript script` |

```okayscript run
import okay.log

var lg = log.Logger(log.Level.Info)
lg.ToStdout()
lg.Debug("not written")
lg.Warning("low on memory")
string t = string("")
log.AppendTime(ref t, 1700000000123456789)
print(t)
```

```output
WARNING low on memory
2023-11-14T22:13:20.123Z
```

### Fields and JSON lines (2026-12-12)

Status: **Implemented**, tested on all three targets (`run/log_fields`). Key/value fields go on every line of a logger
(`With`) or on one message (`At(level)`, then `Str`, `Int`, `Float`, `Bool`, then `Send`). Plain lines get
` key=value` after the message; a value that is empty or holds a space, a control character, `"`, `=` or `\` is quoted
and escaped as a JSON string (`path="/maps/a b.json"`). With `JsonLines()` each line is one JSON object:
`{"time":..,"level":..,"msg":..,` then the fields`}` (RFC 8259 escaping, okay.json's `AppendQuoted`; `"time"` only with
`WithTimes`; a number that is not finite is `null`). `At` on a level that is off gives an Entry that does nothing: no
copy is made and no text is built. Keys should be plain words (the plain form writes them as they are).

| Name | Signature | What it does |
|---|---|---|
| `JsonLines` | `function JsonLines(ref this, bool on = true)` | write each line as one JSON object (false: plain lines again) |
| `With`, `WithInt`, `WithFloat`, `WithBool` | `function With(this, string_view key, string_view value) -> Logger` | a copy of the logger whose every line carries the field (after the ones it has); the logger itself is unchanged |
| `At` | `function At(this, Level level) -> Entry` | a message at `level` to add fields to |
| `Entry.Str`, `Int`, `Float`, `Bool` | `function Str(own this, string_view key, string_view value) -> Entry` | adds a field (nothing when the level is off) |
| `Entry.Send` | `function Send(this, string_view message)` | writes the message with the logger's and the entry's fields |
| `Entry.Line`, `Entry.Enabled` | `function Line(this, string_view message) -> string` | the line `Send` would write (`""` when off); whether the level is on |

```okayscript run
import okay.log

var lg = log.Logger()
lg.ToStdout()
var req = lg.With("request", "r-17")
req.At(log.Level.Warning).Str("path", "/maps/a b.json").Int("bytes", 512).Send("slow read")
req.At(log.Level.Debug).Str("never", "built").Send("not written")
req.JsonLines()
req.At(log.Level.Error).Str("error", "line1\nline2").Bool("retry", true).Send("upstream failed")
```

```output
WARNING slow read request=r-17 path="/maps/a b.json" bytes=512
{"level":"ERROR","msg":"upstream failed","request":"r-17","error":"line1\nline2","retry":true}
```

## okay.dynamic

File: `okayscript/okay/dynamic.okay`. Since 2026-12-04 (design note section 62). All three targets. The module is part of
the prelude of every program that writes the word `dynamic` anywhere (no `import` needed); other programs never read it.
How the language uses the type (literals, `as`, `d[i]`, `d["key"]`, operators, `foreach`, `print`) is on
[Data Types and Variables](Data-Types-and-Variables#dynamic-values-whose-kind-is-known-while-running); this table lists
the names. `okayscript script` has every name here too, with the same answers and panics (since 2026-12-12, design
note 236).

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
| `ParseJson` | `function ParseJson(string_view text) -> dynamic throws JsonError` | reads one JSON value (RFC 8259): whole numbers that fit a long as longs, other numbers as the nearest double, `\u` escapes and surrogate pairs decoded, UTF-8 checked, a key at most once per object, nesting at most 512 deep. Since round E4 it reads with [okay.json](#okayjson)'s Reader (one JSON reader in the library); text such as `tr€`, where a word or a number is followed by bytes that cut a character, was a panic and is now a `JsonError` | `JsonError` |
| `WriteJson`, `ReadJson` | `function WriteJson(this, ref string out)`, `function ReadJson(ref this, ref json.Reader r) throws json.ReadError` | round E4: `dynamic` lists [json.Fields](#okayjson) with these two, so a `dynamic` field of a struct is written as its JSON text and read as any JSON value | `json.ReadError` |
| `JsonError` | `public enum JsonError { Invalid(long line, long column, string_view reason) }` | where (line and column from 1; columns count characters) and what was wrong | |
| `DescribeJsonError` | `function DescribeJsonError(JsonError e) -> string` | `"line L, column C: reason"` | |
| `kJsonMaxDepth` | `public const long kJsonMaxDepth = json.kMaxDepth` | the deepest nesting `ParseJson` reads (512) | |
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

## okay.json

File: `okayscript/okay/json.okay`. Round E4 (2026-12-05, design note 68), **Implemented** on all three targets; not in
the script VM. `import okay.json`. JSON text (RFC 8259) to and from typed values, made from a struct's fields while
compiling (round E3's okay.meta): the writer appends the text field by field and the reader sets each field straight
from the text, with no tree in between. It is also the one JSON reader of the library: okay.dynamic's `ParseJson`
reads with its `Reader`.

**Reading rules** (owner default 8 of the expressiveness plan): a key the text leaves out keeps the field's starting
value; a value of the wrong kind, a whole number out of the field's range or an enum number or name no case has is a
mistake (never a cast); a key no field has is passed over (checked as JSON all the same) unless the type says
`@json(strict)`. Text from outside is untrusted: UTF-8 is checked, a key may appear once per object, nesting stops at
512, and no input makes the reader panic or read outside the text (fuzzed: `tests/run/json_fuzz.okay`,
`tests/fuzz/run_reader_fuzz.sh`).

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Fields` | `public interface Fields { function WriteJson(this, ref string out); function ReadJson(ref this, ref Reader r) throws ReadError }` | a struct that lists it (`struct Cookie : json.Fields`) is written as an object of its fields (in declaration order) and read from one; both have default bodies made field by field; a method the struct writes takes the place of one | OS2140 at a field whose type has no JSON form |
| `Write` | `function Write<T>(T value) -> string` | the JSON text of a value, with no spaces | |
| `AppendTo` | `function AppendTo<T>(ref string out, T value)` | the same, added to the end of `out` | |
| `Read` | `function Read<T>(string_view source) -> T throws ReadError` | the T the text holds (one value, white space around it allowed); a struct starts from `T()`, its fields' starting values | `ReadError` |
| `ReadError` | `public enum ReadError { Invalid(long line, long column, string path, string_view reason) }` | where (line and column from 1; a column counts characters), the place in the document (`cookies[3].sameSite`; empty at the top) and what was wrong | |
| `Describe` | `function Describe(ReadError e) -> string` | `"line L, column C, at path: reason"` | |
| `kMaxDepth` | `public const long kMaxDepth = 512` | the deepest nesting read | |
| `AppendQuoted` | `function AppendQuoted(ref string out, string_view s)` | `s` as a JSON string: quotes, `\"` `\\` and the control characters escaped | |
| `WriteValue`, `ReadValue`, `WriteList`, `ReadList`, `WriteMap`, `ReadMap`, `WriteOptional`, `ReadOptional`, `ReadEnum`, `CloseObject` | | what the default bodies call per field: one generic per kind, chosen with `when T == ...` | |
| `Reader` | `public struct Reader` (`Reader(text)`) | the JSON token reader: `SkipSpace`, `Word`, `Enter`, `ObjectStart`, `ObjectNext`, `Key`, `KeyString`, `ArrayStart`, `ArrayNext`, `Null`, `Bool`, `Whole`, `Unsigned`, `Double`, `NumberEnd`, `NumberValue`, `String`, `Text`, `TextInto`, `Skip`, `Fail`, `FailAt`, `Expected`; for code that reads JSON in its own way (okay.dynamic) | `ReadError` |

What each type is in JSON:

| Type | JSON | Reading |
|---|---|---|
| `bool` | `true`, `false` | |
| whole numbers (`signed char` ... `unsigned long`) | a number with no fraction and no exponent | out of the type's range: a mistake |
| `float`, `double` | a number, the shortest text that reads back the same | NaN and the infinities are written as `null` (JSON has no form for them), which reads back as a mistake; a number too large for the type: a mistake |
| `char` | a string of one character | |
| `string` | a string | |
| `string_view` | a string | written only: reading one is refused while compiling (OS2140), it would point into the text |
| `List<T>` | an array | |
| `Map<string, T>` | an object | each key once; other key types: OS2140 |
| `T?` | `null` or the value | |
| a plain enum | its case's number; with `@json(names)` on the enum, its case's name | a number or name no case has: a mistake |
| a struct that lists `json.Fields` | an object | |
| `dynamic` | any value | |
| anything else (a function value, a class, a pointer, an enum with values) | | OS2140 while compiling, shown at the field |

Attributes (`attribute json(skip, required, names, strict)`; any other word is OS2141): on a field `@json("key")` (the key
in the text), `@json(skip)` (neither written nor read; it keeps its starting value), `@json(required)` (a missing key is
a mistake); on a struct `@json(strict)` (a key no field has is a mistake); on an enum `@json(names)`.

```okayscript run
import okay.json

@json(names) enum Theme { Light, Dark }

struct Window : json.Fields {
    public long width = 1280
    public long height = 720
    bool vsync = true
}
struct Settings : json.Fields {
    @json("player name") public string name
    public Theme theme = Theme.Light
    public Window window
    public List<string> recent
    long? seed
    @json(skip) bool changed = false
}

Settings s = Settings()
s.name = string("Ada")
s.recent.Push(string("level1"))
print(json.Write(s))

try {
    Settings t = try json.Read<Settings>("{\"player name\": \"Bo\", \"theme\": \"Dark\", \"window\": {\"width\": 1920}, \"extra\": 1}")
    print(t.name)
    print(t.theme)
    print(t.window.width)
    print(t.window.height)
    Settings u = try json.Read<Settings>("{\"window\": {\"height\": \"tall\"}}")
} catch (json.ReadError e) {
    print(json.Describe(e))
}
```

```output
{"player name":"Ada","theme":"Light","window":{"width":1280,"height":720,"vsync":true},"recent":["level1"],"seed":null}
Bo
Dark
1920
720
line 1, column 23, at window.height: expected a number, found a string
```

## okay.binary

File: `okayscript/okay/binary.okay`. Round E4 (2026-12-05, design note 68), **Implemented** on all three targets; not in
the script VM. `import okay.binary`. Values to and from our own compact binary form, made from the fields as okay.json
does: for save files and messages a program writes and reads itself. The bytes carry no names, so the reader must use the
same types as the writer; a struct that must change shape keeps a `version` field of its own.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Fields` | `public interface Fields { function WriteBinary(this, ref string out); function ReadBinary(ref this, ref Reader r) throws ReadError }` | a struct that lists it is written as its fields in declaration order (but `@binary(skip)` ones), nothing between them | OS2140 at a field with no binary form |
| `Write` | `function Write<T>(T value) -> string` | the bytes (in a `string`, which okay.fs writes as they are), starting with `OKB` and the form's version | |
| `AppendTo` | `function AppendTo<T>(ref string out, T value)` | the same, added to `out` | |
| `Read` | `function Read<T>(string_view bytes) -> T throws ReadError` | the T the bytes hold; every byte must be used | `ReadError` |
| `ReadError` | `public enum ReadError { Invalid(unsigned long offset, string_view reason) }` | the offset of the byte where reading stopped, and what was wrong | |
| `Describe` | `function Describe(ReadError e) -> string` | `"byte N: reason"` | |
| `kVersion`, `kMaxDepth` | `public const unsigned char kVersion = 1`, `public const long kMaxDepth = 512` | the form's version; the deepest nesting of lists and structs | |
| `Reader`, `PutLittle`, `WriteValue`, `ReadValue` and the other per-kind functions | | what the default bodies call | |

The form, all numbers little-endian: the start `4F 4B 42 01` ("OKB", version 1; another version is refused); `bool` one
byte, 0 or 1; whole numbers their own size (1, 2, 4 or 8 bytes, two's complement); `float` and `double` their IEEE 754
bits (4 or 8 bytes); `char` 4 bytes (at most U+10FFFF, no surrogate); `string` 8 bytes of length, then the UTF-8 bytes;
`List<T>` 8 bytes of count, then the items; `Map<string, T>` 8 bytes of count, then each key and value (each key once);
`T?` one byte 0 or 1, then the value; a plain enum 8 bytes, its case's number (a number no case has is a mistake); a
struct its fields. Every length and count is checked against the bytes left before anything is made from it, UTF-8 is
checked, and no input makes the reader panic or read outside the bytes.

```okayscript run
import okay.binary

struct Save : binary.Fields {
    long version = 1
    public string player
    public List<int> scores
    @binary(skip) bool dirty = false
}

Save s = Save()
s.player = string("Ada")
s.scores.Push(120)
s.scores.Push(95)
string bytes = binary.Write(s)
print(bytes.Length())
try {
    Save back = try binary.Read<Save>(bytes.AsStr())
    print(back.player)
    print(back.scores[1])
    Save cut = try binary.Read<Save>(bytes.AsStr()[0..20])
} catch (binary.ReadError e) {
    print(binary.Describe(e))
}
```

```output
39
Ada
95
byte 12: a length or count larger than the bytes left
```

## okay.math

File: `okayscript/okay/math.okay`; `import okay.math`. Floating-point functions written in OkayScript from IEEE 754-2019
and ISO C Annex F (special values: NaN in gives NaN out, signed zeros kept, the special cases of `Pow` and `Atan2` as
C defines them). All three targets. In `okayscript script` every function but `Narrow` gives the same answers (design
notes 178 and 230; `MinOrFirst`, `MaxOrFirst` and the checked and saturating operations since 2026-12-12). Since
2026-12-12 (design note 235) the transcendental functions (`Sin`, `Exp`, `Pow` and the rest) in `okayscript script` run
okay.math's own compiled code, so a script gives a program's bits (before, the C library's could be 1 ulp apart:
`Sin(2.5)`); `Sqrt`, `Floor` and the other exact ones were always the same. A build of okayscript or the engine for a
platform OkayScript does not compile for yet (MSVC, macOS, the web) still uses the C library there.

**Names** (round E2, 2026-12-05). Each function has one name for every type it means something for: it is a generic
function ([Language Reference: constraints](Language-Reference#built-in-constraints)), made for the type of its
arguments, so `math.Sin(x)` is the `float` version when `x` is a `float` and the `double` version when it is a
`double`. Each version is the same code as the separate function it replaced (the `float` ones compute in `double` and
round once; the old names are listed [below](#names-kept-for-now)). The constraint in the signature says which types:
`Floating` (`float`, `double`), `Number` (every integer type too) or `Ordered` (numbers, `char`, `string_view`,
`string`'s values as `string_view`, structs with `Compare`). The intrinsics `Sqrt` and `Floor` take either width
([above](#built-in-functions-compiler-intrinsics)), and so do `Bits` and `FromBits`. Status: **Implemented**.

**Accuracy** (measured against the C library of the build machine, glibc 2.39, on 1,000,000 inputs per function; the
table is in design note section 24.2): `Sqrt`, `Floor`, `Ceil`, `Trunc`, `Round`, `RoundEven`, `Fmod`, `Abs`, `Min`,
`Max`, `MinOrFirst`, `MaxOrFirst`, `Clamp`, `CopySign`, `Ldexp`, `Frexp`, `NextAfter` and `Fma` are exact. `Expm1`, `Log1p`, the
hyperbolic functions, their inverses and `Cbrt` (design note 170) are within 0.66 ulp of the exact value on 1,000,000
inputs each, on all three targets (the C library's are up to 3.2 ulp off on the same inputs). The others are within 1 ulp (one unit in the last place), most of them correctly
rounded in nearly every case; `Asin` and `Acos` on a `double` (design note 179, a fitted series: about the C library's speed) within 0.67 ulp. `Sin`, `Cos` and `Tan` on a `float` are always correctly rounded (the nearest float to
the exact value; checked on every float, design note section 43.1). Results can differ from the C library's in the last bit; they are the same on every
target.

| Name | Signature | What it does |
|---|---|---|
| `Number`, `Integer`, `Floating` | `interface Number : Ordered {}`, `interface Integer : Number {}`, `interface Floating : Number {}` | the constraints the built-in number types meet (only they: a struct cannot list them, OS2125) |
| `Fieldwise<T>` | `public interface Fieldwise<T>` | round E3: `struct V : math.Fieldwise<float>` (every field one number type T, else OS2133) gets `+`, `-`, `*` and `/` by a T, unary `-`, `Scale`, `Min`, `Max`, `Abs`, `Clamp`, `AllAtLeast`, `AllAtMost` and `v[i]` (Get, At; checked), each made field by field ([Structures and Objects](Structures-and-Objects#fieldwise-maths)) |
| `PI`, `TAU`, `E` | `const PI = 3.141592653589793` (no type) | π, 2π, e; like a literal, each takes the type where it is used (`float pi = math.PI` is the `float` nearest π), `double` when nothing decides |
| `INF`, `NAN` | `const INF = 1.0 / 0.0` (no type) | positive infinity, a quiet NaN, in the type where they are used |
| `Bits`, `FromBits` | `math.Bits(double) -> unsigned long`, `math.Bits(float) -> unsigned int`; `FromBits` the other way | the IEEE 754 bits of a `double` or `float`, and back; the width follows the argument's type (an integer literal given to `FromBits` is an `unsigned long`) |
| `IsNan`, `IsInf`, `IsFinite` | `function IsNan<T: Floating>(T x) -> bool` | NaN? infinite? neither NaN nor infinite? |
| `Abs` | `function Abs<T: Number>(T x) -> T` | absolute value: on `float` and `double` it also clears the sign of -0 and NaN; on a whole number `-x` below zero (which panics on the smallest value in a debug build, as `-x` does); an unsigned value as it is |
| `CopySign` | `function CopySign<T: Floating>(T x, T s) -> T` | `x` with the sign of `s` |
| `Min`, `Max` | `function Min<T: Ordered>(T a, T b) -> T` | on `float` and `double` IEEE 754-2019 minimumNumber/maximumNumber: a NaN counts as missing, -0 is below +0; on the other types the smaller (larger) one, the first when neither is |
| `MinOrFirst`, `MaxOrFirst` | `function MinOrFirst<T: Ordered>(T a, T b) -> T` | design note 82: exactly C++'s `std::min` / `std::max`, `b < a ? b : a` and `a < b ? b : a`: when neither is smaller (equal, two zeros, or a NaN on either side, where every comparison is false) the answer is the **first** argument, so `MinOrFirst(NAN, 1.0)` is NaN and `MinOrFirst(1.0, NAN)` is 1. For ports that must give the C++ answer bit for bit; `Min`/`Max` give the same answer in either order. (Not named `MinNum`: IEEE 754-2008's minNum ignores NaNs, like `Min`.) |
| `Clamp` | `function Clamp<T: Ordered>(T x, T lo, T hi) -> T` | `lo` when below, `hi` when above, else `x` (a NaN `x` stays NaN); `lo <= hi` is the caller's promise |
| `CheckedAdd`, `CheckedSub`, `CheckedMul`, `CheckedDiv` | `function CheckedAdd<T: Integer>(T a, T b) -> T?` | design note 116: the result, or `None` when it is no value of `T` (past either end; for `CheckedDiv` a zero divisor, or the smallest signed value by -1). Never a panic, in any build |
| `SaturatingAdd`, `SaturatingSub`, `SaturatingMul` | `function SaturatingAdd<T: Integer>(T a, T b) -> T` | design note 116: the result, or the nearest value `T` has when it does not fit (`math.SaturatingAdd<unsigned char>(250, 10)` is 255) |
| `AddOverflows`, `SubOverflows`, `MulOverflows`, `DivOverflows` | `math.AddOverflows(a, b) -> bool` (two whole numbers of one type) | design note 116, compiler intrinsics: whether `a + b` (`-`, `*`, `/`) has no value in the operands' type. For 64-bit operands the CPU's overflow or carry flag of the operation itself; a constant when both operands are |
| `MinValue`, `MaxValue` | `math.MinValue<T>() -> T`, `math.MaxValue<T>() -> T` (an integer type) | design note 116, compiler intrinsics: the smallest and the largest value of `T`, constants (`math.MaxValue<short>()` is 32767) |
| `Narrow` | `math.Narrow<To>(x) -> To?` (`x` and `To` whole-number types) | design note 116: `x` as a `To` when `To` has that value, else `None` (`x as To` keeps the low bits without a word). Its body is `NarrowFrom<To, From>` |
| `CountOnes`, `LeadingZeros`, `TrailingZeros` | `math.CountOnes(x) -> int` (any integer type) | design note 116, compiler intrinsics ([above](#built-in-functions-compiler-intrinsics)): bit counts in the value's own width; `LeadingZeros` and `TrailingZeros` of 0 are the width |
| `RotateLeft`, `RotateRight`, `SwapBytes` | `math.RotateLeft(x, n) -> T`, `math.SwapBytes(x) -> T` | design note 116, compiler intrinsics: the bits turned round by `n` modulo the width; the bytes reversed. Worked out while compiling for constants |
| `Trunc`, `Ceil` | `function Trunc<T: Floating>(T x) -> T` | round toward zero / up |
| `Round` | `function Round<T: Floating>(T x) -> T` | nearest whole number, halves away from zero (as C's `round`) |
| `RoundEven` | `function RoundEven<T: Floating>(T x) -> T` | design note 82: nearest whole number, halves to the **even** one (IEEE 754 roundToIntegralTiesToEven; C's `nearbyint`/`rint` in the default rounding mode): 0.5 and -0.5 give 0.0 and -0.0, 1.5 and 2.5 give 2.0; infinities and whole numbers stay, a NaN comes back quiet |
| `Fmod` | `function Fmod<T: Floating>(T x, T y) -> T` | `x - n*y` with `n = trunc(x/y)`, exact; the result has `x`'s sign |
| `Hypot` | `function Hypot<T: Floating>(T x, T y) -> T` | `sqrt(x² + y²)` without overflow on the way; infinity if either is infinite |
| `Sin`, `Cos`, `Tan` | `function Sin<T: Floating>(T x) -> T` | radians; exact argument reduction for every size of `x` |
| `Asin`, `Acos`, `Atan` | `function Asin<T: Floating>(T x) -> T` | inverse functions; NaN outside [-1, 1] for Asin and Acos |
| `Atan2` | `function Atan2<T: Floating>(T y, T x) -> T` | the angle of (x, y) in (-π, π] |
| `Exp`, `Exp2` | `function Exp<T: Floating>(T x) -> T` | eˣ, 2ˣ |
| `Log`, `Log2`, `Log10` | `function Log<T: Floating>(T x) -> T` | natural, base-2, base-10 logarithm; -inf at 0, NaN below 0 |
| `Pow` | `function Pow<T: Floating>(T x, T y) -> T` | xʸ with every special case of ISO C Annex F.10.4.4 |
| `Expm1`, `Log1p` | `function Expm1<T: Floating>(T x) -> T` | design note 170, **Implemented**: eˣ - 1 and ln(1 + x), without the loss of every digit that `Exp(x) - 1` and `Log(1.0 + x)` suffer for x near 0 (`Expm1(1e-20)` is 1e-20); `Log1p(-1)` is -inf, below -1 NaN |
| `Sinh`, `Cosh`, `Tanh` | `function Sinh<T: Floating>(T x) -> T` | design note 170, **Implemented**: the hyperbolic functions; `Sinh` and `Cosh` overflow to infinity only where the value does (\|x\| above about 710.48), `Tanh` is ±1 from \|x\| = 22 on |
| `Asinh`, `Acosh`, `Atanh` | `function Asinh<T: Floating>(T x) -> T` | design note 170, **Implemented**: their inverses; `Acosh` is NaN below 1, `Atanh` ±inf at ±1 and NaN beyond |
| `Cbrt` | `function Cbrt<T: Floating>(T x) -> T` | design note 170, **Implemented**: the real cube root, negative for a negative x (`Cbrt(-8.0)` is -2.0, where `Pow(-8.0, 1.0 / 3.0)` is NaN) |
| `Ldexp` | `function Ldexp<T: Floating>(T x, long n) -> T` | design note 170, **Implemented**: x · 2ⁿ rounded once (C's `ldexp`/`scalbn`): exact while the result is normal; below that rounded to nearest, ties to even; ±inf on overflow, a signed zero on underflow |
| `Frexp` | `function Frexp<T: Floating>(T x, ref long exponent) -> T` | design note 170, **Implemented**: the m with \|m\| in [0.5, 1) and `exponent` with x = m · 2^exponent (C's `frexp`); zeros, infinities and NaN come back as they are, with `exponent` 0 |
| `Fma` | `function Fma<T: Floating>(T a, T b, T c) -> T` | design note 177, **Implemented**: a · b + c rounded once (IEEE 754's fusedMultiplyAdd, C's `fma`): `Fma(0.1, 10.0, -1.0)` is 5.551115123125783e-17, the part of 0.1 · 10 that `0.1 * 10.0 - 1.0` loses; no overflow inside (`Fma(1e308, 2.0, -1e308)` is 1e308). Emulated in software (no CPU instruction): about 4 times the C library's time per call (design note 179: no scaling steps when every operand is between 2^-450 and 2^450, or 2^±900 for `c`) |
| `NextAfter` | `function NextAfter<T: Floating>(T x, T y) -> T` | design note 170, **Implemented**: the next `float` or `double` after x toward y (C's `nextafter`): y when they are equal, NaN when either is; from a zero the smallest subnormal with y's sign |
| `Erf`, `Erfc` | `function Erf<T: Floating>(T x) -> T` | design note 180, **Implemented**: the error function and 1 - erf x, without the loss that `1.0 - math.Erf(x)` suffers for large x (`Erfc(10.0)` is 2.088487583762545e-45); `Erf` is ±1 from 6 on, `Erfc` 0 from 27.3 on and 2 below -6. Within 0.94 ulp (`Erf`) and 0.89 ulp (`Erfc`) on 1,000,000 inputs; the C library's are up to 1.1 and 3.2 ulp off |
| `Gamma`, `LogGamma` | `function Gamma<T: Floating>(T x) -> T` | design note 180, **Implemented**: Γ(x) (C's `tgamma`) and ln \|Γ(x)\| (C's `lgamma`): `Gamma(n)` is (n - 1)! exactly for n up to 20, `Gamma(0.5)` is √π; ±inf at ±0, NaN at the negative whole numbers, +inf above 171.62; `LogGamma` +inf at 0 and the negative whole numbers, 0 at 1 and 2. `Gamma` within 0.76 ulp, `LogGamma` within 1.42 ulp over [-40, 200] (the C library's: 5.4 and 4.0); next to the four places below 0 where \|Γ(x)\| = 1 (x near -2.457, -2.748, -3.144, -3.955) `LogGamma` uses its own series there (design note 183), so it keeps its digits where the value goes through 0. `Erfc`'s answers below the smallest normal double are rounded once |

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
print(math.RoundEven(-2.5))
print(math.RoundEven(3.5))
print(math.Fmod(-7.0, 3.0))
print(math.Min(math.NAN, 1.0))
print(math.MinOrFirst(math.NAN, 1.0))
print(math.MinOrFirst(1.0, math.NAN))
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
print(math.Cbrt(-8.0))
print(math.Expm1(1e-20))
print(math.Tanh(30.0))
print(math.Ldexp(3.0, 4))
long e = 0
print(math.Frexp(48.0, ref e))
print(e)
print(math.Fma(0.1, 10.0, -1.0))
print(math.Erf(0.5))
print(math.Erfc(10.0))
print(math.Gamma(5.0))
print(math.LogGamma(100.0))
```

```output
0.49999999999999994
1024.0
nan
3.0
2.356194490192345
-3.0
-2.0
4.0
-1.0
1.0
nan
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
-2.0
1e-20
1.0
48.0
0.75
6
5.551115123125783e-17
0.5204998778130465
2.088487583762545e-45
24.0
359.1342053695754
```

## okay.meta

File: `okayscript/okay/meta.okay` (its text says what each question does; the compiler answers them). Round E3
(2026-12-05, design note 67), **Implemented** on all three targets; not in the script VM. `import okay.meta`, then
`meta.Fields<T>()` and so on. Nothing here runs while the program runs: each question is worked out where it is
written, so the code it gives is the code a person would write by hand for that type.

| Question | What it gives | Errors |
|---|---|---|
| `when foreach (f in meta.Fields<T>()) { .. }` | one copy of the block per field of the struct or class T, in declaration order, each checked with that field's type | OS2131: not a struct; the name used as a value |
| `f.name`, `f.index` | the field's name (a `string_view` constant) and position (0, 1, ...) | |
| `f.Get(v)` | that field of `v` (`v.x`), a place to read or change; inside a default body of an interface the struct lists, too | |
| `f.Has(@a)`, `f.Has(@a(word))` | whether the field has the attribute (with that argument among its arguments): a `bool` constant | OS2130: unknown attribute |
| `f.Argument(@a, i)` | argument i of the field's `@a` (a constant; a word as its text) | OS2131: no such attribute or argument |
| `f.HasText(@a)`, `f.TextArgument(@a, fallback)` | round E4: whether the field's `@a` has an argument in quotes (a `bool` constant); that argument, or `fallback` when there is none (`f.TextArgument(@json, f.name)`: a field's JSON key) | |
| `when foreach (c in meta.Cases<E>()) { .. }` | one copy per case of the enum E | OS2131: not an enum |
| `c.name`, `c.index`, `c.value`, `c.count` | the case's name, position, number (a plain enum's) and how many values it carries | |
| `c.Is(v)` | whether `v` is that case (a tag test) | |
| `when foreach (f in c.Fields()) { .. }` | one copy per value of the case; `f.Get(v)` reads v's value, where `if (c.Is(v))` around the loop tested a parameter v | OS2131: v not tested |
| `c.Make((f) => value)`, `c.Make()` | the case, made from a value per field | |
| `meta.Make<T>((f) => value)` | a T made field by field: `T { x = .., y = .. }` | OS2131: not a struct |
| `meta.All<T>((f) => condition)` | every field's condition joined with `&&` (`true` for none) | |
| `meta.TypeName<T>()`, `meta.Count<T>()` | T's name (a `string_view` constant); how many fields (an enum: cases), an `unsigned long` constant | |
| `meta.Has<T>(@a)` | whether the type has the attribute (a `bool` constant) | |
| `meta.Refuse("why")` | round E4: stops the compile with OS2140 and the reason, where the code that holds it is kept: in the block of a `when T == ...` chain that holds for a type a library cannot take. Reached from a copy made for a field (also through the generic functions it calls), it is shown at that field | OS2140 |

`meta.Count<T>()` (and the other constant questions) may size an array: `bool[meta.Count<T>()] seen` (round E4). To
choose code by a type, use `when T == float`, `when T == List` (any List), `when T == enum` (a plain enum) or `when T :
math.Integer` (T meets an interface or a constraint) in a generic ([Language Reference](Language-Reference#a-choice-by-type)).

An `if` whose condition a copy answers by itself (`f.Has(@x)`, `f.index == 0`) keeps only the branch taken in that copy,
as `when` does, so the other branch may use what only some fields have. A mistake in a copy names the field; in a copy
the library makes for a type (Equality's Equals, `==` on an enum) it is shown at the field's declaration (OS2132). Inside
a generic checked once against its constraints (T only a type parameter) nothing is unrolled: each instance does it.
Fields have no visibility of their own yet, so meta sees every field (a type that does not list an interface is not
given its methods, which is the opt-in the plan asks for).

```okayscript run
import okay.meta

attribute unit

struct Reading {
    @unit("C") public double temperature
    public long id
}

function Show<T>(T v) {
    print(meta.TypeName<T>())
    when foreach (f in meta.Fields<T>()) {
        print(f.name)
        if (f.Has(@unit)) {
            print(f.Argument(@unit, 0))
        }
        print(f.Get(v))
    }
}
function Doubled<T>(T v) -> T {
    return meta.Make<T>((f) => f.Get(v) + f.Get(v))
}

Reading r = Reading { temperature = 21.5, id = 7 }
Show(r)
print(Doubled(r).id)
print(meta.Count<Reading>())
```

```output
Reading
temperature
C
21.5
id
7
14
2
```

## okay.random

File: `okayscript/okay/random.okay`; `import okay.random`. **Implemented** (design note 118) on all three targets. In
`okayscript script` every function gives the same numbers for a seed (design notes 178 and 229; `ForkNamedBytes`
and `ShuffleI32` since 2026-12-12, and `Shuffle` of a fixed array changes that array, as in programs).
`random.Rng` is the engine's deterministic generator (`okay::Rng` in `engine/include/okay/Core/Rng.hpp`), moved here
from `engine.core.rng` so there is one copy (the engine module keeps only its C interface on top of it). PCG32 (M. E.
O'Neill, 2014): the same sequence on every platform for the same seed and stream; `Rng(42, 54)` gives O'Neill's published
reference output (`a15c02b7 7b47f409 ...`). Ranges draw again instead of taking the remainder of a biased value, so every
result is equally likely (no modulo bias). **Not for secrets**: PCG32 can be predicted from its output (cryptography
stays with libsodium, CLAUDE.md rule 18). For a different sequence each run, seed from the clock:
`random.Rng(os.UnixTimeNs() as unsigned long)`.

| Name | Signature | What it does | Panics |
|---|---|---|---|
| `Rng` | `public struct Rng` with `constructor(unsigned long seed, unsigned long stream = 0)` | a generator; two with the same seed and stream give the same numbers | |
| `Seed` | `function Seed(ref this, unsigned long seed, unsigned long stream = 0)` | start again | |
| `NextUInt32`, `NextUInt64` | `function NextUInt32(ref this) -> unsigned int` | raw output (64 bits: two draws) | |
| `Below`, `Below64` | `function Below(ref this, unsigned int n) -> unsigned int`; `Below64(unsigned long n)` | a whole number in `[0, n)` without modulo bias (n of 0 or 1 gives 0) | |
| `RangeI32`, `RangeI64` | `function RangeI64(ref this, long min, long max) -> long` | an integer in `[min, max)`; `max <= min` gives `min` | |
| `Between` | `function Between(ref this, long min, long max) -> long` | an integer in `[min, max]`, both ends included (the whole 64-bit range works) | |
| `Value`, `ValueDouble` | `function Value(ref this) -> float` | a float in `[0, 1)` (24 bits), a double (53 bits) | |
| `RangeF32`, `RangeF64` | `function RangeF64(ref this, double min, double max) -> double` | in `[min, max)` | |
| `Bool`, `Chance` | `function Chance(ref this, float p) -> bool` | a coin; true with probability `p` | |
| `Gaussian` | `function Gaussian(ref this, float mean = 0.0, float stddev = 1.0) -> float` | normal distribution (Box-Muller, two draws) | |
| `Shuffle`, `ShuffleList` | `function Shuffle<T>(ref this, T[] items)`; `ShuffleList<T>(ref this, ref List<T> items)` | every order equally likely (Fisher-Yates); `ShuffleI32` is the C interface's form | |
| `Pick` | `function Pick<T>(ref this, T[] items) -> T` | one item, chosen evenly | `Pick from an empty slice` |
| `WeightedIndex` | `function WeightedIndex(ref this, float[] weights) -> int` | an index with probability in proportion to its weight; -1 when no weight is positive | |
| `Fork`, `ForkNamed` | `function Fork(this, unsigned long id) -> Rng` | a generator of its own stream, made from this one's seed and stream (not its position); the same id gives the same child | |
| `GetState`, `SetState`, `STATE_TEXT_LENGTH` | `function GetState(this, unsigned char[] out) -> unsigned long` | the state as 73 bytes of text (`pcg32:` and four 16-digit hex numbers), and back (`false`, nothing changed, for text that is not one) | |
| `Equals` | `function Equals(this, Rng o) -> bool` | the same position in the same stream | |

```okayscript run
import okay.random

random.Rng r = random.Rng(42, 54)
print($"{r.NextUInt32():x8}")
random.Rng dice = random.Rng(7)
bool ok = true
for i in 0..1000 {
    long d = dice.Between(1, 6)
    if (d < 1 || d > 6) { ok = false }
}
print(ok)
List<long> deck = List<long>()
for i in 0..10 {
    deck.Push(i as long)
}
dice.ShuffleList(ref deck)
deck.Sort()
print(deck)
```

```output
a15c02b7
true
[0, 1, 2, 3, 4, 5, 6, 7, 8, 9]
```

## okay.time

File: `okayscript/okay/time.okay`; `import okay.time`. **Implemented** (design note 120) on all three targets. Calendar
dates and times in **UTC**: a Unix time to a date and back, the weekday, the day of the year, ISO 8601 / RFC 3339 text
both ways (also with an offset such as `+02:00`), lengths of time (`Duration`), adding them and months and years to a
time, ISO 8601 week dates, and reading text by a `Format` pattern. Time zones and local time are
[okay.zone](#okayzone), a module of its own so that a program that only needs UTC carries no file reading (okay.time
imports nothing). The calendar is the Gregorian one carried back before 1582 (proleptic); years are numbered as ISO 8601
does (year 0 is 1 BC, `-0001` is 2 BC). Unix time has no leap seconds, so a second of 60 is refused, and a day is
always 86400 seconds here. For the time now: `time.FromUnixNs(os.UnixTimeNs())` (okay.time does not import okay.os).
The calendar part is the one engine.okayguard.backend uses (moved here; one copy).

**Months and years** (`AddMonths`, `AddYears`): the day of the month stays, and when the new month is shorter it is cut
to that month's last day: 2024-01-31 plus 1 month is 2024-02-29, plus 13 months 2025-02-28; 2024-02-29 plus 1 year is
2025-02-28. So adding a month and taking it away again can end on an earlier day.

| Name | Signature | What it does |
|---|---|---|
| `DateTime` | `public struct DateTime : Equality, Ordered, Copying` | `year` (long), `month` 1 to 12, `day`, `hour`, `minute`, `second`, `nanosecond` (int); the default is 1970-01-01T00:00:00Z; fields may be set directly (`time.DateTime { year = 2024, month = 2, day = 29 }`); `a < b` and `Compare` put valid times in time order |
| `UnixSeconds` | `function UnixSeconds(this) -> long` | seconds since 1970-01-01T00:00:00Z (negative before), without the nanoseconds |
| `UnixNs` | `function UnixNs(this) -> long` | nanoseconds since then; a `long` holds the years 1678 to 2262 |
| `Weekday` | `function Weekday(this) -> int` | ISO 8601's: 1 Monday to 7 Sunday |
| `DayOfYear` | `function DayOfYear(this) -> int` | 1 for 1 January, up to 366 |
| `Valid` | `function Valid(this) -> bool` | every field in range, the day inside its month |
| `Format` | `function Format(this, string_view pattern) -> string` | design note 184, **Implemented**: the time by a pattern: `%Y` year, `%m` month, `%d` day, `%H` hour (00-23), `%I` hour (01-12), `%p` AM/PM, `%M` minute, `%S` second, `%L` milliseconds, `%j` day of the year, `%a`/`%A` weekday (`Tue`/`Tuesday`), `%b`/`%B` month (`Nov`/`November`), `%%` a `%`; anything else as written; English names, UTC: `t.Format("%a %d %b %Y %H:%M")` is `Tue 14 Nov 2023 22:13`. Also in `okayscript script` |
| `HttpDate` | `function HttpDate(this) -> string` | HTTP's date text (RFC 9110 5.6.7, IMF-fixdate): `Sun, 06 Nov 1994 08:49:37 GMT`, the nanoseconds left out (since 2026-12-10, design note 124) |
| `Iso` | `function Iso(this) -> string` | `2023-11-14T22:13:20Z`; with nanoseconds a fraction of 3, 6 or 9 digits; a year outside 0000 to 9999 with a sign (`+10000`, `-0001`) |
| `IsoOffset` | `function IsoOffset(this, int offsetSeconds) -> string` | RFC 3339 text of the moment as seen `offsetSeconds` east of UTC: 12:00 UTC with 7200 is `2024-07-01T14:00:00+02:00`; 0 is `+00:00`; an offset with seconds gets them after another colon (`+00:53:28`, ISO 8601 but not RFC 3339) |
| `Add`, `Subtract` | `function Add(this, Duration d) -> DateTime` | the moment moved by a `Duration` (back for `Subtract`, or a negative one) |
| `AddSeconds`, `AddDays` | `function AddDays(this, long n) -> DateTime` | `n` seconds or `n` days of 86400 seconds later (earlier when negative) |
| `AddMonths`, `AddYears` | `function AddMonths(this, long n) -> DateTime` | the same day and time of day `n` months (years) later or earlier, the day cut to the month's last day (above) |
| `Since` | `function Since(this, DateTime earlier) -> Duration` | how long after `earlier` this is (negative when before): `b.Since(a)` is b - a |
| `IsoWeek` | `function IsoWeek(this) -> WeekDate` | the ISO 8601 week date: weeks start on Monday, week 1 has the year's first Thursday; 2021-01-03 is 2020-W53-7, 2024-12-30 is 2025-W01-1 |
| `Duration` | `public struct Duration : Equality, Ordered, Copying` | a length of time: `seconds` (long) plus `nanosecond` 0 to 999999999 (half a second back is -1 and 500000000); `Plus`, `Minus`, `Negated`, `IsNegative`, `TotalNanoseconds` (a long holds about 292 years), `Iso` (`PT26H3M4.500S`, `PT0S`, `-PT0.500S`; hours, minutes and seconds only, so a day is `PT24H`) |
| `Nanoseconds`, `Milliseconds`, `Seconds`, `Minutes`, `Hours`, `Days` | `function Hours(long n) -> Duration` | a `Duration` from a whole number (a day is 86400 seconds) |
| `WeekDate` | `public struct WeekDate : Equality, Ordered, Copying` | `year` (the week-numbering year), `week` 1 to 53, `weekday` 1 Monday to 7 Sunday; `Iso()` is `2020-W53-4` |
| `WeeksInYear` | `function WeeksInYear(long year) -> int` | 52 or 53: the week of 28 December |
| `FromWeekDate` | `function FromWeekDate(long year, int week, int weekday, ref DateTime out) -> bool` | the date of a week date, at midnight; `false` (and `out` unchanged) for a week outside 1 to `WeeksInYear(year)` or a weekday outside 1 to 7 |
| `AppendOffset` | `function AppendOffset(ref string o, long offsetSeconds, bool colon)` | an offset as `+02:00` / `-05:30` (`colon`) or `+0200` / `-0530`, seconds added when there are any |
| `FromUnix` | `function FromUnix(long seconds, long nanosecond = 0) -> DateTime` | the date and time `seconds` after 1970-01-01T00:00:00Z |
| `FromUnixNs` | `function FromUnixNs(long ns) -> DateTime` | the same from nanoseconds |
| `FromDays` | `function FromDays(long days) -> DateTime` | the date `days` days after 1970-01-01, at midnight |
| `DaysFromCivil` | `function DaysFromCivil(long year, int month, int day) -> long` | days from 1970-01-01 to a date (not checked: day 32 counts on into the next month) |
| `IsLeapYear` | `function IsLeapYear(long year) -> bool` | every 4th year, not every 100th, but every 400th |
| `DaysInMonth` | `function DaysInMonth(long year, int month) -> int` | 28 to 31; 0 for a month outside 1 to 12 |
| `ParseIso` | `function ParseIso(string_view s, ref DateTime out) -> bool` | reads `2023-11-14` (midnight) or `2023-11-14T22:13:20Z` with an optional fraction (up to 9 digits kept), `t` or a space for `T`, `z`, or an offset `+HH:MM` / `-HH:MM`; `false` (and `out` unchanged) for anything else |
| `ParseIsoOffset` | `function ParseIsoOffset(string_view s, ref DateTime out, ref int offsetSeconds) -> bool` | `ParseIso` that also gives the text's offset east of UTC (0 for `Z` and a date alone); `out.IsoOffset(offsetSeconds)` writes it back |
| `ParseFormat` | `function ParseFormat(string_view s, string_view pattern, ref DateTime out) -> bool` | the counterpart of `Format` for `%Y %m %d %H %I %p %M %S %L %j %a %A %b %B %%`; other pattern characters must be in the text as they are; `%m %d %H %I %M %S` take 2 digits, `%L` and `%j` 3, `%Y` 4 after an optional `-`, or 4 to 12 when no digit mark follows straight away (`%Y%m%d` reads `20240229`); English names, case counts; a field the pattern lacks keeps 1970-01-01 00:00:00. `false` (and `out` unchanged) for text that does not fit, a field out of range, `%I` without `%p`, `%p` not agreeing with `%H`, `%j` or a weekday not agreeing with the date, or text left over |
| `NS_PER_SECOND`, `SECONDS_PER_DAY` | `public const long` | 1000000000 and 86400 |

```okayscript run
import okay.time

time.DateTime t = time.FromUnix(1700000000)
print($"{t.Iso()} weekday {t.Weekday()} day {t.DayOfYear()}")
time.DateTime p = time.DateTime()
if (time.ParseIso("2024-02-29T08:30:00.25+02:00", ref p)) {
    print($"{p.Iso()} = {p.UnixSeconds()} s, {p.nanosecond} ns")
}
print(time.ParseIso("2023-02-29", ref p))
print(time.FromUnixNs(-1).Iso())
time.DateTime jan31 = time.DateTime { year = 2024, month = 1, day = 31, hour = 9 }
print($"{jan31.AddMonths(1).Iso()} {jan31.AddDays(1).Add(time.Minutes(90)).Iso()}")
print($"{time.DateTime { year = 2024, month = 3, day = 1 }.Since(jan31).Iso()} {jan31.IsoWeek().Iso()}")
print(time.FromUnix(1719835200).IsoOffset(7200))
if (time.ParseFormat("Tue 14 Nov 2023 22:13", "%a %d %b %Y %H:%M", ref p)) {
    print(p.Iso())
}
```

```output
2023-11-14T22:13:20Z weekday 2 day 318
2024-02-29T06:30:00.250Z = 1709188200 s, 250000000 ns
false
1969-12-31T23:59:59.999999999Z
2024-02-29T09:00:00Z 2024-02-01T10:30:00Z
PT711H 2024-W05-3
2024-07-01T14:00:00+02:00
2023-11-14T22:13:00Z
```

## okay.test

File: `okayscript/okay/test.okay` (design note 114, **Implemented** 2026-12-08, run by `okayscript test` on Linux
x86-64; not yet run on Windows). The checks of [`okayscript test`](Compiler-Commands-and-Options#okayscript-test). A
module file that imports it marks its tests with `@test`.

| Name | Signature | What it does |
|---|---|---|
| `@test` | `public attribute test` | marks a test: a function with no parameters and no result (`@t.test` when imported `as t`) |
| `Equal` | `function Equal<T>(T got, T want)` | `got == want`, else the test fails with `Equal: got X, want Y` (any type with `==` and text: numbers, bool, char, strings, structs) |
| `True` | `function True(bool condition)` | the condition holds, else `True: the condition is false` |
| `Near` | `function Near(double got, double want, double within)` | at most `within` apart (two NaNs count as near), else `Near: got X, want Y (within Z)` |
| `RunnerPicked` | `function RunnerPicked(string_view name) -> bool` | used by the program `okayscript test` makes: whether the program was started for the test `name` |

A failed check ends its test: it writes `check failed: ...` on standard error and panics, so the stack trace gives the
line and column of the check. A test is an ordinary function, so it can also be called by hand:

```okayscript run
module test_by_hand
import okay.test

@test
function AddsUp() {
    test.Equal(2 + 2, 4)
    test.True(10 > 3)
    test.Near(0.1 + 0.2, 0.3, 0.000001)
}

function main() {
    AddsUp()
    print("checked")
}
```

```output
checked
```

## okay.os

File: `okayscript/okay/os.okay`; `import okay.os`. The process: arguments, environment, clocks, sleeping, exiting,
running other programs, the current folder, the CPU count, and the error type `IoError` that `okay.os` and `okay.fs`
use. All three targets; the work is done by `okay.os.layer` (one file per system).
In `okayscript script` (the command line's script VM) `Args`, `Env`, `SetEnv`, `UnsetEnv`, `EnvList`, `MonotonicNs`,
`UnixTimeNs`, `SleepMs` and `Exit` give the same answers (since 2026-12-12, design note 219; the Windows parts not
run here).

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Args` | `function Args() -> List<string>` | the program's arguments: `[0]` the program as started, then each argument. Linux: the bytes the system gave. Windows: the command line split by Microsoft's rules. **Empty in an object** (`--emit obj`) on Linux. | |
| `Write` | `function Write(long fd, string_view text)` | writes all of `text` to descriptor `fd` (1 output, 2 error), no newline | errors are ignored |
| `Env` | `function Env(string_view name, ref string out) -> bool` | appends the value of environment variable `name` to `out`; `false` if not set. Names: exact on Linux, any case on Windows. | |
| `SetEnv` | `function SetEnv(string_view name, string_view value) throws IoError` | sets variable `name` to `value` (made when missing) for this program and the programs it starts with `Run`. Linux: the program's own copy of its environment (made at the first change; safe from several threads); Windows: `SetEnvironmentVariableW`. | `InvalidArgument` (empty name, `=` in the name, a 0 byte) |
| `UnsetEnv` | `function UnsetEnv(string_view name) throws IoError` | removes variable `name`; one that is not set is fine | `InvalidArgument` |
| `EnvList` | `function EnvList() -> List<string>` | every variable as `"NAME=value"` (Windows' hidden `=C:` entries left out) | |
| `MonotonicNs` | `function MonotonicNs() -> long` | nanoseconds on a clock that never goes back (for measuring time) | |
| `UnixTimeNs` | `function UnixTimeNs() -> long` | the wall clock: nanoseconds since 1970-01-01 00:00:00 UTC | |
| `SleepMs` | `function SleepMs(long ms)` | waits `ms` milliseconds (0 or less: returns at once) | |
| `Exit` | `function Exit(int code)` | ends the program now with `code` (0 to 255 on Linux). **Nothing is cleaned up** (no destructor runs, no leak report); output already written is kept (`print` and `os.Write` are not buffered; an `io.Writer`'s buffer is lost unless flushed first). | |
| `Run` | `function Run(string_view program, List<string> args) -> long throws IoError` | runs a program, waits, returns its exit code (128 + the signal number if a signal ended it, Linux). A name without `/` is looked up in `PATH` (Linux); Windows searches as `CreateProcessW` documents and adds `.exe`. | `NotFound`, other IoErrors |
| `RunCapture` | `function RunCapture(string_view program, List<string> args, ref string output) -> long throws IoError` | like `Run`, and appends what the program writes to its standard output to `output` | same |
| `RunIn` | `function RunIn(string_view folder, string_view program, List<string> args) -> long throws IoError` | like `Run`, with `folder` as the program's current folder (Linux `chdir` in the started copy; Windows `CreateProcessW`'s current directory). A relative `program` path is from `folder` on Linux; give a full path or a name found through `PATH`. | `NotFound` (no folder), `NotAFolder`, as `Run` |
| `RunCaptureIn` | `function RunCaptureIn(string_view folder, string_view program, List<string> args, ref string output) -> long throws IoError` | `RunIn` with the output captured as `RunCapture` does | same |
| `CurrentDir` | `function CurrentDir() -> string throws IoError` | the current folder, a full path | IoError |
| `SetCurrentDir` | `function SetCurrentDir(string_view path) throws IoError` | design note 171, **Implemented**: make `path` the current folder; relative paths and programs started later start there (Linux `chdir`, Windows `SetCurrentDirectoryW`) | IoError: `NotFound`, `NotAFolder` for a file; the current folder is unchanged after a failure |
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
`PipeClosed` "the other end of the pipe is closed", `DeviceFailed` "input/output error", `NotSupported` "not supported
on this system" (Linux 95; signal watching on Windows), and `Other(int number)`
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

### Signals: a graceful end (2026-12-12)

Status: **Implemented** on linux-x64 and linux-arm64 (tested on linux-x64: `run/os_signals`; the arm64 simulator of the
test run does not pass these system calls through, so arm64 is built but unverified); **not supported on Windows yet**
(every call gives `NotSupported`, `run/os_signals_windows`: Windows' console events come to a handler that
`SetConsoleCtrlHandler` registers and Windows calls on a thread of its own, and the language cannot hand kernel32 such a
callback yet).

`WatchSignals` blocks the signals asked for (`rt_sigprocmask`), so they no longer end the program, and reads them from a
descriptor (`signalfd`) instead: the program learns of them when it asks, in plain code. **Call it on the main thread
before any thread is started** (`spawn`, `thread.Pool`, okay.async's workers, okay.net's reactor): blocking is per
thread and a thread inherits it when it starts, so a thread started earlier does not block the signals, and one the
kernel hands to it still ends the program. Programs started with `Run` or okay.process get them unblocked again. One
watcher at a time; closing it leaves the signals blocked, and those that come meanwhile wait for the next watcher. As
signal(7) says, a signal that is sent again before it was read is one signal, not two.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Signal` | `public enum Signal { Hangup, Interrupt, Quit, User1, User2, Terminate }` | SIGHUP 1, SIGINT 2 (Ctrl+C), SIGQUIT 3, SIGUSR1 10, SIGUSR2 12, SIGTERM 15 (the "stop" of kill, systemd and container runtimes); the numbers are the same on x86-64 and arm64 | |
| `SignalNumber` | `function SignalNumber(Signal s) -> int` | its Linux number | |
| `SignalFromNumber` | `function SignalFromNumber(long number) -> Signal?` | the Signal of a number; `None` for one that cannot be watched (SIGKILL 9 and SIGSTOP 19 can never be caught) | |
| `SignalName` | `function SignalName(Signal s) -> string_view` | `"SIGTERM"` and so on | |
| `WatchSignals` | `function WatchSignals(Signal[] signals) -> SignalWatcher throws IoError` | blocks `signals` in this thread and opens the watcher | `InvalidArgument` (empty list), `InUse` (another watcher is open), `NotSupported` (Windows) |
| `SignalWatcher.Wait` | `function Wait(this) -> Signal throws IoError` | waits for a watched signal (one that came before is given at once) | `NotOpen` after Close |
| `SignalWatcher.WaitFor` | `function WaitFor(this, long ms) -> Signal? throws IoError` | waits at most `ms` milliseconds (0, or less: only looks); `None` when the time ran out | `NotOpen` |
| `SignalWatcher.Handle` | `function Handle(this) -> long` | the descriptor, readable while a signal waits: add it to an okay.net `Poller` (`p.Add(w.Handle(), token, net.kReadable)`) and read it with `WaitFor(0)`; -1 once closed | |
| `SignalWatcher.Close` | `function Close(ref this)` | stops watching (also when the watcher ends); another `WatchSignals` may follow | |
| `ProcessId` | `function ProcessId() -> long` | this program's process id | |
| `SendSignal` | `function SendSignal(long pid, Signal s) throws IoError` | sends `s` to process `pid` (`kill`) | `Other(3)` no such process, `NotAllowed`, `NotSupported` (Windows) |

```okayscript run
import okay.os

try {
    var w = try os.WatchSignals([os.Signal.Interrupt, os.Signal.Terminate])
    try os.SendSignal(os.ProcessId(), os.Signal.Terminate)
    os.Signal s = try w.Wait()
    print(os.SignalName(s))
    os.Signal? none = try w.WaitFor(10)
    print(none is None)
} catch (os.IoError e) {
    print(os.ErrorText(e))
}
```

```output
SIGTERM
true
```

A server's main thread usually waits for the signal and then tells the other threads to stop
(`os.Signal s = try w.Wait()`, then close the listening socket or a `sync.Channel`).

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
| `OpenReadWrite` | `function OpenReadWrite(string_view path) -> File throws os.IoError` | opens to read and write anywhere in it; made if missing, kept as it is if there | IoError |
| `File.IsOpen` | `function IsOpen(this) -> bool` | is it open | |
| `File.Read` | `function Read(ref this, ref string out, unsigned long max) -> unsigned long throws os.IoError` | appends up to `max` bytes to `out`; returns how many (0 at the end) | `NotOpen` after Close |
| `File.Write` | `function Write(ref this, string_view data) throws os.IoError` | writes all of `data` | IoError |
| `File.Close` | `function Close(ref this) throws os.IoError` | closes now; closing a closed File does nothing | IoError |
| `File.Seek` | `function Seek(ref this, long offset, SeekFrom from) -> unsigned long throws os.IoError` | moves the position the next `Read`/`Write` starts at, `offset` bytes from the start, the current position or the end; returns the new position. A position past the end is allowed (a write there makes the file longer, the gap reads as zero bytes). Linux `lseek`; Windows `SetFilePointerEx`. | `InvalidArgument` (before the start), `NotOpen` |
| `File.Position` | `function Position(ref this) -> unsigned long throws os.IoError` | where the next `Read`/`Write` starts | `NotOpen` |
| `File.ReadAt` | `function ReadAt(ref this, ref string out, unsigned long max, unsigned long offset) -> unsigned long throws os.IoError` | appends up to `max` bytes from byte `offset` to `out` without moving the position; how many (0 at or past the end). Linux `pread64`; Windows keeps the position, reads there and puts it back (not one step: another thread moving the same File's position meanwhile is not kept apart). | `NotOpen`, IoError |
| `File.WriteAt` | `function WriteAt(ref this, string_view data, unsigned long offset) throws os.IoError` | writes all of `data` at byte `offset` (the file grows when needed) without moving the position. Linux `pwrite64` (a File from `OpenAppend` writes at the end there whatever the offset: use `OpenReadWrite`). | `NotOpen`, IoError |
| `File.Truncate` | `function Truncate(ref this, unsigned long size) throws os.IoError` | makes the file `size` bytes long: cut, or made longer with zero bytes at the end; the position does not move. Linux `ftruncate`; Windows `SetFileInformationByHandle` (FileEndOfFileInfo). | `InvalidArgument` (a size above 2^63 - 1; on Linux also a file not opened to write), `NotAllowed` (Windows: not opened to write), `NotOpen` |
| `File.Sync` | `function Sync(ref this) throws os.IoError` | waits until the file's changed bytes and its size are on the disk, so they are kept if the machine stops (a `Write` alone leaves them in the operating system's memory for a while). Linux `fsync`; Windows `FlushFileBuffers`. | `NotOpen`, IoError |
| `SeekFrom` | `enum SeekFrom { Start, Current, End }` | where `Seek` counts from | |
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
| `Copy` | `function Copy(string_view from, string_view to) throws os.IoError` | design note 118, **Implemented**: the file's bytes into `to` (made if missing, emptied if there), 64 KiB at a time; not its permissions or times | `IsAFolder` for a folder, `NotFound`, IoError |
| `TempDir` | `function TempDir() -> string` | design note 118, **Implemented**: the folder for temporary files: Linux `$TMPDIR`, else `/tmp`; Windows `TMP`, `TEMP`, `USERPROFILE`, else the Windows folder (GetTempPath2W's order) | |
| `MakeTempDir` | `function MakeTempDir(string_view prefix, string_view folder = "") -> string throws os.IoError` | design note 118, **Implemented**: makes a new empty folder `prefix` + 12 random letters and digits in `folder` (`TempDir()` when empty) and gives its path; only this call made it. Removing it is yours (`RemoveAll`) | IoError; `AlreadyExists` after 100 names taken |
| `CreateTemp` | `function CreateTemp(string_view prefix, ref string path, string_view folder = "") -> File throws os.IoError` | design note 118, **Implemented**: makes a new empty file the same way (opened "a new file only": Linux `O_EXCL`, Windows `CREATE_NEW`), open to read and write; its path into `path` | as MakeTempDir |
| `IsAbsolute` | `function IsAbsolute(string_view path) -> bool` | design note 118, **Implemented**: does the path not depend on the current folder: `/a`; on Windows `C:\a` and `\\server\share\a` (not `\a` or `C:a`) | |
| `Normalize` | `function Normalize(string_view path) -> string` | design note 118, **Implemented**, text only: `.` and empty names left out, each `..` takes the name before it away (at the root it is dropped; at the start of a relative path it stays); names joined with `/` on every target, a root kept as written; `.` when nothing is left. A `..` after a symbolic link is taken as written | |
| `Absolute` | `function Absolute(string_view path) -> string throws os.IoError` | design note 118, **Implemented**: the path from the current folder (`os.CurrentDir`), normalized; on Windows `\a` takes the current drive, `C:a` is joined to the current folder as written | IoError of `CurrentDir` |
| `Relative` | `function Relative(string_view base, string_view target) -> string` | design note 118, **Implemented**, text only: the path from folder `base` to `target` (both normalized): `../c` from `a/b` to `a/c`, `.` for the same. Different roots (absolute and relative, or two drives), or a base that climbs with `..` past where the target starts, give the normalized `target` back. Windows compares names without ASCII case | |
| `Walk` | `function Walk(string_view root) -> List<WalkEntry> throws os.IoError` | design note 118, **Implemented**: everything below the folder `root`, depth first, each folder's names in `ListDir` order, a folder before what is in it. Symbolic links are followed (as `Stat`); deeper than 64 folders stops | `NotAFolder`; `InvalidArgument` past 64 levels |
| `WalkEntry` | `struct WalkEntry { string path; bool isDir; unsigned long depth }` | one thing a Walk found: `root` joined with the names below it, whether it is a folder, its depth (1 for the root's own entries) | |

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

Changing a file in place and reading it at an offset:

```okayscript run
import okay.os
import okay.fs

string base = string("")
if (!os.Env("OKAY_TEST_DIR", ref base)) {
    base.Append(".")
}
string path = fs.Join(base.AsStr(), "record.bin")
try {
    try fs.WriteAll(path.AsStr(), "name=old;size=10")
    fs.File f = try fs.OpenReadWrite(path.AsStr())
    try f.WriteAt("new", 5)
    string part = string("")
    try f.ReadAt(ref part, 7, 9)
    print(part.AsStr())
    print(try f.Position())
    print(try f.Seek(-2, fs.SeekFrom.End))
    string tail = string("")
    try f.Read(ref tail, 10)
    print(tail.AsStr())
    try f.Truncate(8)
    try f.Sync()
    try f.Close()
    print(try fs.ReadAll(path.AsStr()))
} catch (os.IoError e) {
    print(os.ErrorText(e))
}
```

```output
size=10
0
14
10
name=new
```

Copying, temporary folders, path helpers and a walk (design note 118):

```okayscript run
import okay.os
import okay.fs

string base = string("")
if (!os.Env("OKAY_TEST_DIR", ref base)) {
    base.Append(".")
}
try {
    string dir = try fs.MakeTempDir("demo-", base.AsStr())
    try fs.WriteAll(fs.Join(dir.AsStr(), "a.txt").AsStr(), "hello")
    try fs.MakeDir(fs.Join(dir.AsStr(), "sub").AsStr())
    try fs.Copy(fs.Join(dir.AsStr(), "a.txt").AsStr(), fs.Join(dir.AsStr(), "sub/b.txt").AsStr())
    foreach (e in try fs.Walk(dir.AsStr())) {
        print($"{e.depth} {e.isDir} {fs.Relative(dir.AsStr(), e.path.AsStr())}")
    }
    try fs.RemoveAll(dir.AsStr())
} catch (os.IoError e) {
    print(os.ErrorText(e))
}
print(fs.Normalize("a/./b/../c//d"))
print(fs.Relative("game/levels", "game/art/sky.png"))
```

```output
1 false a.txt
1 true sub
2 false sub/b.txt
a/c/d
../art/sky.png
```

## okay.io

File: `okayscript/okay/io.okay`; `import okay.io` (and `import okay.os` to name `os.IoError`). Buffered reading and
writing: a `Reader` takes bytes from a file or standard input in 64 KiB reads and hands them out a line or a count at
a time; a `Writer` gathers small writes and gives them to the system in large ones. All three targets (Linux `read` and
`write`, Windows `ReadFile` and `WriteFile`). A Reader or a Writer belongs to one thread at a time. `print` and
`os.Write` are not buffered and go around a Writer's buffer: `Flush` a Writer of standard output before you `print`.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Reader` | `public struct Reader` | a buffered reader; one from `OpenReader` or `ReaderOf` closes its file when it ends | |
| `OpenReader` | `function OpenReader(string_view path) -> Reader throws os.IoError` | a Reader of the file at `path` | `NotFound`, as `fs.Open` |
| `ReaderOf` | `function ReaderOf(own fs.File f) -> Reader` | a Reader of an open File (the Reader closes it) | |
| `Stdin` | `function Stdin() -> Reader` | a Reader of standard input (left open) | |
| `PrintError` | `function PrintError<T>(T value)` | design note 118, **Implemented**: the value's text (its `AppendText`, as `print` shows it) and a line end on standard error, written at once; for messages that must not mix with a program's output. All of standard input at once: `io.Stdin().ReadAll(ref text)` | |
| `Reader.ReadLine` | `function ReadLine(ref this, ref string line) -> bool throws os.IoError` | the next line into `line` (cleared first), without its `\n` and without a `\r` just before it; `false` at the end when nothing was left. A last line without `\n` is a line. | `NotOpen` after `Close`, IoError |
| `Reader.ReadBytes` | `function ReadBytes(ref this, ref string out, unsigned long n) -> unsigned long throws os.IoError` | appends up to `n` bytes to `out`: `n`, fewer only at the end. Large reads go straight into `out`. | same |
| `Reader.ReadAll` | `function ReadAll(ref this, ref string out) -> unsigned long throws os.IoError` | appends everything left; how many bytes | same |
| `Reader.Close` | `function Close(ref this) throws os.IoError` | closes the file the Reader owns (standard input stays open); reading after it is `NotOpen` | IoError |
| `Reader` constructor | `constructor(own fs.File f)` | what `ReaderOf` calls | |
| `Writer` | `public struct Writer` | a buffered writer; what is written reaches the file at `Flush`, when the buffer is full, at `Close`, or when the Writer ends (errors there are lost: `Flush` or `Close` to see them) | |
| `CreateWriter` | `function CreateWriter(string_view path) -> Writer throws os.IoError` | a Writer of the file at `path`, made if missing, emptied if there | IoError |
| `AppendWriter` | `function AppendWriter(string_view path) -> Writer throws os.IoError` | a Writer that adds to the end of the file, made if missing | IoError |
| `WriterOf` | `function WriterOf(own fs.File f) -> Writer` | a Writer of an open File (the Writer closes it) | |
| `Stdout`, `Stderr` | `function Stdout() -> Writer` | a Writer of standard output or error (left open) | |
| `Writer.Write` | `function Write(ref this, string_view data) throws os.IoError` | all of `data`, into the buffer (straight to the file when it is 64 KiB or more) | `NotOpen`, IoError |
| `Writer.WriteLine` | `function WriteLine(ref this, string_view data) throws os.IoError` | `data` and `\n` | same |
| `Writer.Flush` | `function Flush(ref this) throws os.IoError` | the buffer to the file now | IoError |
| `Writer.Close` | `function Close(ref this) throws os.IoError` | `Flush`, then close the file the Writer owns | IoError |
| `Writer` constructor | `constructor(own fs.File f)` | what `WriterOf` calls | |

```okayscript run
import okay.os
import okay.fs
import okay.io

string base = string("")
if (!os.Env("OKAY_TEST_DIR", ref base)) {
    base.Append(".")
}
string path = fs.Join(base.AsStr(), "log.txt")
try {
    io.Writer w = try io.CreateWriter(path.AsStr())
    for (long i = 1; i <= 1000; i++) {
        try w.WriteLine($"entry {i}")
    }
    try w.Write("windows line end\r\n")
    try w.Close()
    io.Reader r = try io.OpenReader(path.AsStr())
    string line = string("")
    long lines = 0
    string last = string("")
    while (try r.ReadLine(ref line)) {
        lines++
        last = string(line.AsStr())
    }
    print(lines)
    print(last.AsStr())
    print(last.Length())
} catch (os.IoError e) {
    print(os.ErrorText(e))
}
io.Writer out = io.Stdout()
try {
    try out.Write("buffered ")
    try out.WriteLine("output")
    try out.Flush()
} catch (os.IoError e) {
    print(os.ErrorText(e))
}
```

```output
1001
windows line end
16
buffered output
```

Reading standard input line by line (compiled only: the wiki checker gives a program no input):

```okayscript check
module main
import okay.os
import okay.io

function main() {
    io.Reader input = io.Stdin()
    string line = string("")
    long count = 0
    try {
        while (try input.ReadLine(ref line)) {
            count++
        }
    } catch (os.IoError e) {
        print(os.ErrorText(e))
    }
    print(count)
}
```

## okay.sync

File: `okayscript/okay/sync.okay`; `import okay.sync`. Tools to share data between threads. All three targets (locks
wait with `futex` on Linux, with SRW locks and condition variables on Windows). Timed waits (`LockFor`, `WaitFor`,
`ReadFor`, `WriteFor`) take milliseconds and measure them on the monotonic clock (`clock_gettime`; on Windows
`QueryPerformanceCounter`). Rules and examples: [Multithreading and Async](Multithreading-and-Async).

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
| `Guard.Get` | `function Get(this) -> ref T` | the data, to read, inside one statement | when the Guard does not hold its lock |
| `Guard.Held` | `function Held(this) -> bool` | does the Guard hold its lock? (`false` only from `LockFor` or `TryLock` when the lock was not got) | |
| `LockFor` | `function LockFor(this, long ms) -> Guard<T>` | waits at most `ms` milliseconds for the lock; check `Held()` | |
| `TryLock` | `function TryLock(this) -> Guard<T>` | takes the lock only if it is free now; check `Held()` | |
| `Condition` | `public struct Condition` | threads wait for a change to a Mutex's data; check the data again in a loop (a wait can end without a Notify) | |
| `Condition.Wait` | `function Wait<T>(this, ref Guard<T> g)` | lets the lock go and sleeps in one step; holds the lock again when it returns | when `g` does not hold its lock |
| `Condition.WaitFor` | `function WaitFor<T>(this, ref Guard<T> g, long ms) -> bool` | as `Wait`, at most `ms` milliseconds: `false` when the time ran out | as `Wait` |
| `NotifyAll`, `NotifyOne` | `function NotifyAll(this)` | wakes every waiter (at least one) | |
| `Once` | `public struct Once` | work done once, by whichever thread asks first | |
| `Once.Do` | `function Do<F: () => void>(this, F f)` | runs `f()` if no `Do` ran before; returns once it has run (others wait) | |
| `Once.Done` | `function Done(this) -> bool` | has the work been done? | |
| `WaitGroup` | `public struct WaitGroup` | waits until a count of pieces of work is done | |
| `Add`, `Done` | `function Add(this, unsigned int n)` | `n` more pieces; `Done()`: one piece ended | `Done` more often than `Add` |
| `WaitGroup.Wait`, `WaitFor` | `function WaitFor(this, long ms) -> bool` | until the count is 0 (`WaitFor`: at most `ms` milliseconds; `false` when the time ran out) | |
| `Count` | `function Count(this) -> unsigned int` | the pieces not done yet | |
| `Semaphore` | `public struct Semaphore` | **Implemented** (2026-12-12): a count of free places; at most that many threads hold one at a time. A taker sleeps on the count (futex; Windows: the OS layer's wait), a giver wakes as many as it gives | |
| `Semaphore(places)` | `constructor(unsigned int places)` | starts with `places` free places (0: every `Acquire` waits for a `Release`) | |
| `Acquire` | `function Acquire(this)` | takes a place, waiting as long as it takes | |
| `TryAcquire` | `function TryAcquire(this) -> bool` | takes a place only if one is free now | |
| `AcquireFor` | `function AcquireFor(this, long ms) -> bool` | waits at most `ms` milliseconds for a place: `false` when the time ran out (nothing taken) | |
| `Release` | `function Release(this, unsigned int n)` | gives back `n` places and wakes up to `n` waiters | more than 4294967295 free places |
| `Available` | `function Available(this) -> unsigned int` | the free places now (for reports: other threads change it at once) | |
| `Barrier` | `public struct Barrier` | **Implemented** (2026-12-12): a meeting point for a fixed number of threads, used again round after round | |
| `Barrier(threads)` | `constructor(unsigned int threads)` | waits for `threads` threads each round | `threads` is 0 |
| `Barrier.Wait` | `function Wait(this) -> bool` | waits until all the threads of this round have arrived; `true` for exactly one of them, the last to arrive (to do the work between rounds alone) | |
| `Size`, `Rounds` | `function Rounds(this) -> unsigned int` | the threads each round waits for; how many rounds have ended | |
| `RwLock<T>` | `public struct RwLock<T>` | many readers at once or one writer, with the data inside (T Transferable and Shareable: OS2082, OS2083). A waiting writer keeps new readers out. | |
| `RwLock<T>(value)` | `constructor(own T value)` | | |
| `Read`, `ReadFor` | `function Read(this) -> ReadGuard<T>` | read access until the ReadGuard ends; `ReadFor(ms)` waits at most `ms` milliseconds (check `Held()`) | |
| `Write`, `WriteFor` | `function Write(this) -> Guard<T>` | write access, as `Mutex.Lock`; `WriteFor(ms)` waits at most `ms` milliseconds (check `Held()`) | |
| `ReadGuard<T>` | `public struct ReadGuard<T>` | read access; `Get()` and `Held()`; cannot leave the function that took it (OS2088) | `Get` when not held |
| `Guard` constructor | `constructor(ptr<T> d, ptr<unsigned int> l)` | **internal** (what `Lock` calls) | |
| `Channel<T>` | `public struct Channel<T>` | a bounded queue between threads (many senders, many receivers) | |
| `Channel<T>(capacity)` | `constructor(unsigned long capacity)` | | `a Channel needs room for at least 1 item` |
| `Send` | `function Send(this, own T value) -> bool` | waits while full; `false` (and the value cleaned up) after `Close` | |
| `Receive` | `function Receive(this, ref T out) -> bool` | waits while empty; the next item into `out`; `false` once closed and empty | |
| `Close` | `function Close(this)` | no more sends; receivers get the items left, then `false` | |
| `TrySend` | `function TrySend(this, own T value) -> bool` | design note 118, **Implemented**: sends only if there is room now; `false` when full or closed (the value is cleaned up then) | |
| `SendFor` | `function SendFor(this, own T value, long ms) -> bool` | design note 118, **Implemented**: waits at most `ms` milliseconds for room; `false` when the time ran out or the channel is closed (the value cleaned up) | |
| `TryReceive` | `function TryReceive(this, ref T out) -> bool` | design note 118, **Implemented**: the next item only if one is there now; `false` when empty (open or closed: `Closed()` says which) | |
| `ReceiveFor` | `function ReceiveFor(this, ref T out, long ms) -> bool` | design note 118, **Implemented**: waits at most `ms` milliseconds for an item; `false` when the time ran out, or closed and empty | |
| `Closed`, `Length` | `function Closed(this) -> bool` | design note 118, **Implemented**: whether `Close` was called; how many items wait now (for reports: other threads change it at once) | |
| `SendDroppingOldest` | `function SendDroppingOldest(this, own T value) -> int` | 2026-12-12, **Implemented**: sends without ever waiting; when full, the oldest item is dropped (cleaned up) to make room. 1 sent, 2 sent after dropping one, 0 closed (the value cleaned up) | |
| `Select` | `public struct Select` | design note 120, **Implemented**: waits on several channels at once; cases are `Receive` calls inside `while (sel.Next())`; the first ready case written wins | |
| `Select(ms)` | `constructor(long ms = -1)` | at most `ms` milliseconds; 0 only looks once (the default branch); negative: no limit | |
| `Select.Next` | `function Next(ref this) -> bool` | starts the next round; waits until a channel changes when the last round received nothing; `false` once a case received, the time ran out or every channel is closed and empty | |
| `Select.Receive` | `function Receive<T>(ref this, Channel<T> c, ref T out) -> bool` | one case: the next item of `c` into `out` if it has one now and no earlier case of the round received | |
| `Which`, `TimedOut`, `AllClosed` | `function Which(this) -> long` | the case that received (or -1); whether the time ran out; whether every case's channel was closed and empty | |
| `Shared<T>` | `public shareable class Shared<T>` | one T on the heap read by many threads; ends with its last owner | |
| `Shared<T>(v)` | `constructor(own T v)` | | |
| `Clone` | `function Clone(this) -> Shared<T>` | another owner (an atomic count) | |
| `Get` | `function Get(this) -> ref T` | the T, to read only (changing it through `Get` is OS2006) | |

### Topics: publish/subscribe between threads (2026-12-12)

Status: **Implemented**, tested on all three targets (`run/sync_topic`).

A `Topic<T>` hands every message to every subscriber. Each subscriber has a bounded inbox of its own (a `Channel<T>`);
`Publish` puts a copy of the value into each open inbox and **never waits**: when an inbox is full its oldest message is
dropped to take the new one, and counted (`Dropped`), so a slow subscriber loses old messages and holds up nobody. T must
have `Copy()` (numbers, `bool`, `char`, `string`, and structs and enums made `Copying`): each subscriber gets its own
copy. Publish, Subscribe and Subscribers may be called from any thread (the list of inboxes is under a `Mutex`). Share
the Topic as a Channel is shared (`sync.Shared<sync.Topic<T>>`); a `Subscription` may move to the thread that reads it.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Topic<T>` | `public struct Topic<T>`, `constructor()` | a topic with no subscribers | |
| `Subscribe` | `function Subscribe(this, unsigned long capacity) -> Subscription<T>` | a new subscriber with an inbox of `capacity` messages; it gets what is published after this call; on a closed Topic the subscription is closed at once | panic for capacity 0 |
| `Publish` | `function Publish(this, T value) -> unsigned long` | a copy to every open subscriber, without waiting; how many got it (0 after `Close`) | |
| `Subscribers` | `function Subscribers(this) -> unsigned long` | the open subscribers now (closed ones are taken off the list here or at the next `Publish`) | |
| `Published` | `function Published(this) -> unsigned long` | how many times `Publish` ran while open | |
| `Close`, `Closed` | `function Close(this)` | ends the Topic: every inbox closes (its reader gets what is left, then `false`) | |
| `Subscription<T>` | `public struct Subscription<T>` | one subscriber's end; its end (or `Close`) unsubscribes | |
| `Receive`, `TryReceive`, `ReceiveFor` | `function Receive(this, ref T out) -> bool` | as `Channel`'s: wait for the next message, only look, or wait at most `ms`; `false` once closed and empty | |
| `Dropped` | `function Dropped(this) -> unsigned long` | messages dropped from this inbox because it was full (the oldest each time) | |
| `Pending` | `function Pending(this) -> unsigned long` | messages waiting now | |
| `Inbox` | `function Inbox(this) -> ref Channel<T>` | the inbox, for a `Select` case: `sel.Receive(sub.Inbox(), ref msg)` | |
| `Close`, `Closed` | `function Close(this)` | unsubscribe: nothing more comes in; what waits can still be received | |

```okayscript run
module topic_example
import okay.sync

function main() {
    var prices = sync.Topic<long>()
    var fast = prices.Subscribe(8)
    var slow = prices.Subscribe(2)
    for i in 1..5 {
        prices.Publish((i * 10) as long)
    }
    long p = 0
    while (fast.TryReceive(ref p)) {
        print(p)
    }
    print(slow.Dropped())
    while (slow.TryReceive(ref p)) {
        print(p)
    }
    slow.Close()
    print(prices.Subscribers())
}
```

```output
10
20
30
40
2
30
40
1
```

```okayscript run
module sync_example
import okay.thread
import okay.sync

sync.Once once
sync.WaitGroup group
sync.Mutex<long> total

function Piece(long n) {
    {
        var g = total.Lock()
        g.At() += n
    }
    group.Done()
}

function main() {
    once.Do(() => print("once"))
    once.Do(() => print("not again"))
    group.Add(3)
    var a = spawn Piece(1)
    var b = spawn Piece(2)
    var c = spawn Piece(3)
    print(group.WaitFor(5000))
    var g = total.Lock()
    print(g.Get())
    print(total.TryLock().Held())
}
```

```output
once
true
6
false
```

A Semaphore lets at most two of five threads in at once; a Barrier makes three threads finish each round together
(copying either one is refused, as for a Mutex: OS2058, OS2059):

```okayscript run
module semaphore_example
import okay.thread
import okay.sync

function main() {
    sync.Semaphore two = sync.Semaphore(2)
    sync.Atomic<long> inside = sync.Atomic<long>(0)
    sync.Atomic<long> most = sync.Atomic<long>(0)
    thread.Scope((s) => {
        for i in 0..5 {
            s.Start(() => {
                two.Acquire()
                long now = inside.Add(1, sync.Order.SeqCst) + 1
                if (now > most.Load(sync.Order.SeqCst)) {
                    most.Store(now, sync.Order.SeqCst)
                }
                inside.Sub(1, sync.Order.SeqCst)
                two.Release(1)
            })
        }
    })
    print(most.Load(sync.Order.SeqCst) <= 2)
    print(two.TryAcquire())
    print(two.AcquireFor(1))
    print(two.AcquireFor(1))

    sync.Barrier meet = sync.Barrier(3)
    sync.Atomic<long> lasts = sync.Atomic<long>(0)
    thread.Scope((s) => {
        for i in 0..3 {
            s.Start(() => {
                for round in 0..4 {
                    if (meet.Wait()) {
                        lasts.Add(1, sync.Order.SeqCst)
                    }
                }
            })
        }
    })
    print(lasts.Load(sync.Order.SeqCst))
    print(meet.Rounds())
}
```

```output
true
true
true
false
4
4
```

## okay.thread

File: `okayscript/okay/thread.okay`; `import okay.thread` (required to use `spawn`, OS2080). All three targets (Linux
`clone` with a 1 MiB stack and a 1 MiB guard; Windows `CreateThread`). Not in objects (`--emit obj`, OS2087).

| Name | Signature | What it does |
|---|---|---|
| `spawn F(args)` | (language) | starts `F(args)` on a new thread; gives a `thread.Handle<R>` |
| `spawn () => body` | (language) | starts the lambda on a new thread with its own copies of what it uses (round E7); gives a `thread.Handle<R>` |
| `Handle<T>` | `public struct Handle<T>` | a running thread. If it ends without `Join`, its destructor waits for the thread. |
| `Join` | `function Join(own this) -> T` | waits for the thread; its function's result (`thread.NoResult` for a `void` function) |
| `Number` | `function Number(this) -> unsigned long` | the thread's number: 1 for the first started, 2 for the next... |
| `NoResult` | `public struct NoResult` | what `Join` gives for a function without a result |
| `Current` | `function Current() -> unsigned long` | the number of the thread running this (0 on the main thread) |
| `Gather<R, F>` | `function Gather<R, F: (unsigned long) => R>(unsigned long count, F task) -> List<R>` | runs `task(i)` for `i` in 0..count, each on its own thread (the caller runs the last); all have ended when it returns; the results in order of `i`. The lambda reads the caller's variables in place (design note 71). |
| `Each<F>` | `function Each<F: (unsigned long, unsigned long) => void>(unsigned long count, unsigned long parts, F task)` | runs `task(first, end)` over 0..count cut into `parts` nearly equal ranges (at least 1, at most `count`), one thread each; returns when all have ended |
| `Scope<F>` | `function Scope<F: (Tasks) => void>(F body)` | runs `body(s)`; every task it starts with `s.Start` has ended when `Scope` returns |
| `Tasks` | `public struct Tasks` | a Scope's tasks; only lent to the Scope's lambda (it cannot be kept or given to a task) |
| `Start<F>` | `function Start<F: () => void>(this, F task)` | starts `task()` on a thread of its own; the Scope waits for it |
| `GatherThrowing`, `EachThrowing`, `ScopeThrowing`, `Tasks.StartThrowing` | (as above, with `throws E`) | what a call of `Gather`, `Each`, `Scope` or `Start` becomes when its lambda throws: every task ends, then the first error in task order is thrown. Written as `Gather` (..) in programs. |
| `Pool` | `public struct Pool` | a fixed set of worker threads that run jobs; when it ends its workers finish and are joined |
| `Pool(count)` | `constructor(unsigned long count)` | starts `count` workers (at least 1) |
| `Pool.Gather` | `function Gather<R, F: (unsigned long) => R>(this, unsigned long count, F task) -> List<R>` | as `thread.Gather`, but the jobs run on the pool's workers (no thread started per call); the same lambda rules |
| `Pool.Each` | `function Each<F: (unsigned long, unsigned long) => void>(this, unsigned long count, unsigned long parts, F task)` | as `thread.Each`, on the pool's workers |
| `Pool.Workers` | `function Workers(this) -> unsigned long` | how many workers |
| `Pool.GatherThrowing`, `Pool.EachThrowing` | (with `throws E`) | what `pool.Gather` and `pool.Each` become when the lambda throws: every job ends, then the first error in job order |
| `RunOwned`, `RunOwnedNothing` | `function RunOwned<R, F: () => R>(own F task) -> R` | **internal**: what `spawn () => body` starts |
| `SpawnBlock`, `SpawnStart`, `ThreadEnter`, `ThreadLeave` | `unsafe` | **internal**: what the compiler's `spawn` calls |

```okayscript run
import okay.thread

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

A Pool keeps its workers between calls, so many small rounds of work do not start a thread each time:

```okayscript run
import okay.thread

var pool = thread.Pool(4)
long total = 0
for round in 0..3 {
    List<long> squares = pool.Gather(10, (i) => (i * i) as long)
    foreach (v in squares) {
        total += v
    }
}
print(pool.Workers())
print(total)
```

```output
4
855
```

## okay.async

File: `okayscript/okay/async.okay`; `import okay.async` (a program with an `async function` must import it: OS2200).
**Implemented** (2026-12-05, design note 73) on all three targets; linux-arm64 in our simulator and windows-x64 through
our stand-ins only. The scheduler and the task types that `async function` and `await` use. Not in the script VM:
scripts have their own `delay(ms)` and tasks with no import (see
[Multithreading and Async](Multithreading-and-Async#async-and-await-in-the-script-vm)).

| Name | Signature | What it does |
|---|---|---|
| `Task<T>` | `public struct Task<T>` | what a call of an `async function F() -> T` gives at once; F's body runs on a worker thread |
| `.Wait()` | `function Wait(own this) -> T` | this thread sleeps until the task ends; gives its result (the task is used up) |
| `.Done()` | `function Done(this) -> bool` | whether the task has ended |
| `TaskThrows<T, E>` | `public struct TaskThrows<T, E>` | the same for `async function F() -> T throws E`; `Wait()` throws E (`try t.Wait()`, `t.Wait() catch v`) |
| `Delay` | `function Delay(long ms) -> Task<Nothing>` | a task that ends `ms` milliseconds from now; `await async.Delay(10)` waits without holding a thread |
| `Nothing` | `public struct Nothing` | the result of a task whose function gives no value |
| `Offload` | `function Offload() -> Task<Nothing>` | (73.7) `await async.Offload()` moves the rest of the async function onto the **blocking pool** (up to 64 threads apart from the workers) until its next `await` or its end; waited for with `Wait()` it ends at once |
| `ReadFile` | `function ReadFile(string_view path) -> TaskThrows<string, os.IoError>` | (73.7) `fs.ReadAll` on the blocking pool; fails as `fs.ReadAll` |
| `WriteFile`, `AppendFile` | `function WriteFile(string_view path, string_view data) -> TaskThrows<Nothing, os.IoError>` | (73.7) `fs.WriteAll` and `fs.Append` on the blocking pool; fail as those |
| `Complete`, `TaskOf<T>`, `LockWord`, `UnlockWord` | | for tasks made by hand (okay.net's readiness waits): put the result at 64, then `Complete` |

Inside an `async function`, `await t` waits for a task and gives its result; elsewhere use `t.Wait()`. A task that is
neither awaited nor waited for is waited for when its variable ends (its result is cleaned up). The workers (one per
CPU, at least 2, at most 64) start with the first task and run until the program ends. The other functions of the
module (`NewTask`, `Start`, `AwaitReady`, `Complete` ...) are `unsafe` and are called by the code the compiler makes
for `async` and `await` (and by okay.net for its readiness waits); a program does not call them.

```okayscript run
import okay.async

async function Twice(long x) -> long {
    await async.Delay(100)
    return x * 2
}

var t = Twice(21)
print(t.Done())
print(t.Wait())
```

```output
false
42
```

## okay.process

File: `okayscript/okay/process.okay`; `import okay.process`. Programs that run beside this one (design note 73.7): start
one without waiting (in a folder of its own and with a changed environment: `StartWith`), talk to it through pipes,
wait for it (with a time limit, or from async code), ask it to stop, or end it. All three targets; the work is done by
`okay.os.layer` (Linux: clone, chdir, execve with its own envp, pipes, a pidfd on Linux 5.3 and later; Windows:
CreatePipe, CreateProcessW with lpCurrentDirectory and a sorted UTF-16 environment block, WaitForSingleObject,
TerminateProcess). The Windows parts are checked only through the `--windows-stand-ins` build (Linux stand-ins of
kernel32), not on Windows itself. `os.Run` and `os.RunCapture` (and `RunIn`, `RunCaptureIn`) stay the simple "run and
wait" forms.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `kInput`, `kOutput`, `kError` | `const long` (1, 2, 4) | which of the program's standard handles come through pipes (join with `|`; 0: it shares this program's) | |
| `Start` | `function Start(string_view program, List<string> args, long pipes) -> Process throws os.IoError` | starts it (found as `os.Run` finds a program) and does not wait; it gets this program's folder and environment (with the changes `os.SetEnv` and `os.UnsetEnv` made) | `NotFound`, ... |
| `StartSettings` | `public struct StartSettings` (`StartSettings()`) | **Implemented** (2026-12-12): how `StartWith` starts a program; made empty (this program's folder and environment) | |
| `.InFolder` | `function InFolder(ref this, string_view path)` | the program's current folder | |
| `.SetVar`, `.RemoveVar` | `function SetVar(ref this, string_view name, string_view value)` | a variable set (made when missing) or removed for the program; the changes apply in the order they were made | |
| `.EmptyEnvironment` | `function EmptyEnvironment(ref this)` | the program starts from no variables at all (then the `SetVar` ones); a program may need some to run (Windows programs often need `SystemRoot`) | |
| `.Environment` | `function Environment(this) -> List<string> throws os.IoError` | the "NAME=value" texts the program would get. Names compare as the system does: Linux exactly, Windows without the case of ASCII letters (other letters exactly: Windows folds those too) | `InvalidArgument` (an empty name, '=' or a 0 byte in it) |
| `StartWith` | `function StartWith(string_view program, List<string> args, long pipes, StartSettings settings) -> Process throws os.IoError` | **Implemented** (2026-12-12): `Start` in the settings' folder with their environment (Windows: the block sorted by name, as CreateProcessW requires) | `NotFound` (folder or program), `NotAFolder`, `InvalidArgument` |
| `Process` | `.Write(string_view)`, `.CloseInput()`, `.Read(ref string out, unsigned long max) -> unsigned long`, `.ReadError(...)`, `.Wait() -> long`, `.WaitTimeout(long ms, ref long code) -> bool`, `.Done() -> bool`, `.Stop()`, `.Kill()`, `.Id()`, `.IsStarted()` | `Read` gives 0 when the program closed its output. `Wait` gives the exit code (Linux: 128 + the signal when one ended it). `WaitTimeout` is false when it still runs after `ms`. `Stop` (2026-12-12) asks it to stop: Linux sends SIGTERM, which the program may catch to clean up (one that does not ends with 143); Windows has no such request for a console program, so it is ended at once with exit code 143 (it cannot clean up). `Kill` ends it at once (exit code 137 on every system). A program that has ended is not an error for either. When the Process ends the pipes close; the program is not stopped | `NotOpen` (not piped, or never started), `PipeClosed` |
| `.WaitAsync()`, `.ReadAsync(max)`, `.ReadErrorAsync(max)`, `.WriteAsync(data)` | `-> async.TaskThrows<long / string / Nothing, os.IoError>` | the same as tasks, run on okay.async's blocking pool | as above |

```okayscript run
import okay.os
import okay.process

try {
    List<string> args = List<string>()
    args.Push(string("-c"))
    args.Push(string("cat; exit 4"))
    process.Process p = try process.Start("sh", args, process.kInput | process.kOutput)
    try p.Write("piped through cat\n")
    p.CloseInput()
    string out = string("")
    while (try p.Read(ref out, 100) > 0) {
    }
    print(out.AsStr().Trim())
    print(try p.Wait())
} catch (os.IoError e) {
    print(os.ErrorText(e))
}
```

```output
piped through cat
4
```

A program in another folder with one variable set and one removed, then one asked to stop:

```okayscript run
import okay.os
import okay.process

try {
    try os.SetEnv("GREETING", "hello")
    process.StartSettings settings = process.StartSettings()
    settings.InFolder("/")
    settings.SetVar("NAME", "child")
    settings.RemoveVar("GREETING")
    List<string> args = List<string>()
    args.Push(string("-c"))
    args.Push(string("pwd; echo \"$NAME [$GREETING]\""))
    process.Process p = try process.StartWith("sh", args, process.kOutput, settings)
    string out = string("")
    while (try p.Read(ref out, 100) > 0) {
    }
    os.Write(1, out.AsStr())
    print(try p.Wait())
    List<string> wait = List<string>()
    wait.Push(string("-c"))
    wait.Push(string("sleep 30"))
    process.Process sleeper = try process.Start("sh", wait, 0)
    try sleeper.Stop()
    print(try sleeper.Wait())
} catch (os.IoError e) {
    print(os.ErrorText(e))
}
```

```output
/
child []
0
143
```

## okay.net

File: `okayscript/okay/net.okay`; `import okay.net`. Networking (stage 14): IPv4 and IPv6 addresses, TCP connections
and listeners, UDP sockets, name lookup and a readiness poller. All three targets; the work is done by `okay.net.layer`
(one file per system: Linux system calls, Windows Winsock in `ws2_32.dll`). Not in the script VM. TLS on a
`TcpStream` comes from [okay.tls](#okaytls) (2026-12-12): the stream stays a `TcpStream`, its reads and writes go through
TLS. Unix domain sockets (2026-12-12): `ConnectUnix`, `ListenUnix` (below).

Every call that waits blocks its thread, unless the socket was made non-blocking (`SetNonBlocking(true)`): then a call
that would wait throws `NetError.WouldBlock`, and a `Poller` says when to call again. `SetTimeout(ms)` bounds each wait
of `Read`, `Write`, `Accept` and `ReceiveFrom`: when it runs out the call throws `TimedOut` and the socket stays
usable. `Read`, `Write`, `Accept`, `SendTo` and `ReceiveFrom` do not change the value, so one thread may read while
another writes. A socket is closed when its value ends (or by `Close`).

**Async** (design note 73.7): `ReadAsync`, `WriteAsync`, `AcceptAsync` and `ConnectAsync` give tasks. A task that would
wait is parked with one **reactor** thread that waits on a `Poller` for every such socket of the program (epoll on Linux,
`WSAPoll` on Windows) and puts it back on okay.async's run queue when its socket is ready; a waiting task holds no
thread. Linux reads and writes with `MSG_DONTWAIT`; Windows makes the socket non-blocking for them, and the blocking
calls then still wait as asked (they wait for readiness and try again). One `ReadAsync` and one `WriteAsync` at a time
may wait on a socket. Not yet: time limits on the async calls, UDP async calls, cancelling a waiting task.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Address` | `public struct Address : Equality, Hashing` | `family` (4 or 6), `bytes` (16; IPv4 uses the first 4), `port`, `scope` (IPv6 zone number). `==` compares all; `print` writes `1.2.3.4:80` or `[::1]:80` | |
| `V4` | `function V4(unsigned char a, b, c, d, unsigned short port) -> Address` | `a.b.c.d:port` | |
| `Loopback4`, `Loopback6`, `Any4`, `Any6` | `function Loopback4(unsigned short port) -> Address` | `127.0.0.1`, `::1`, `0.0.0.0`, `::` with that port | |
| `ParseHost` | `function ParseHost(string_view text, unsigned short port) -> Address throws NetError` | `"10.0.0.1"`, `"::1"`, `"[::1]"`, `"fe80::1%3"` (RFC 4291 text; IPv4 with no leading zeros) | `BadAddress` |
| `ParseAddress` | `function ParseAddress(string_view text) -> Address throws NetError` | with a port: `"10.0.0.1:80"`, `"[::1]:80"` | `BadAddress` |
| `.HostText()`, `.Text()` | `-> string` | without the port (RFC 5952: `2001:db8::1`, `::ffff:1.2.3.4`), and with it | |
| `.WithPort(p)`, `.IsV4()`, `.IsV6()`, `.IsLoopback()` | | | |
| `ParsePrefix`, `.Within(network, bits)` | `function ParsePrefix(string_view text, ref Address network, ref int bits) -> bool`, `Address.Within(Address network, int bits) -> bool` | an address block in CIDR form (`"10.0.0.0/8"`, `"fd00::/8"`; RFC 4632, RFC 4291 2.3), and whether an address is in one (same family, same first `bits` bits; port and zone not compared) | false for text that is not a block |
| `Connect` | `function Connect(Address to) -> TcpStream throws NetError` | a TCP connection | `Refused`, `TimedOut`, `NetworkUnreachable`, ... |
| `ConnectTimeout` | `function ConnectTimeout(Address to, long ms) -> TcpStream throws NetError` | the same, giving up after `ms` | `TimedOut`, ... |
| `ConnectHost` | `function ConnectHost(string_view host, unsigned short port, long ms) -> TcpStream throws NetError` | `Lookup(host)`, then each address in turn (`ms` each; less than 0: no limit) | the last error |
| `TcpStream` | `.Read(ref string out, unsigned long max) -> unsigned long`, `.ReadExact(ref string out, unsigned long n)`, `.Write(string_view)`, `.SetTimeout(ms)`, `.SetNoDelay(bool)`, `.SetNonBlocking(bool)`, `.ShutdownWrite()`, `.LocalAddress()`, `.PeerAddress()`, `.Handle()`, `.IsOpen()`, `.Close()` | `Read` appends up to `max` bytes and gives how many: **0 means the other end closed**. `ReadExact` reads exactly `n` (`Reset` if the stream ends first). `Write` writes all. `SetNoDelay(true)`: small writes go out at once | `Reset`, `BrokenPipe`, `TimedOut`, `WouldBlock`, `Closed` |
| `LineBuffer` | `.ReadLine(TcpStream s, unsigned long max, ref string line) -> bool`, `.ReadBytes(TcpStream s, unsigned long n, ref string out)`, `.Buffered()`, `.Clear()` | **Implemented** (2026-12-12): the bytes read from a stream and not used yet, taken as lines (without the LF and a CR before it; `false` when no LF came within `max` bytes) and as counted runs; the reading half of okay.smtp, okay.pop3 and okay.imap. `Buffered` says whether the other end sent bytes ahead (checked before a STARTTLS handshake) | `Reset` when the stream ends first |
| `Listen` | `function Listen(Address at) -> TcpListener throws NetError` | listens (backlog 128). Port 0: the system picks one (`LocalAddress` says which). An IPv6 address takes IPv6 only | `AddressInUse`, ... |
| `TcpListener` | `.Accept() -> TcpStream`, `.SetTimeout(ms)`, `.SetNonBlocking(bool)`, `.LocalAddress()`, `.Handle()`, `.IsOpen()`, `.Close()` | the next connection (a blocking stream even when the listener is non-blocking) | `TimedOut`, `WouldBlock` |
| `ConnectUnix` | `function ConnectUnix(string_view name, long ms = -1) -> TcpStream throws NetError` | **Tested and functional** on linux-x64 (2026-12-12; Windows 10+ AF_UNIX written, not run; the ARM64 simulator not run): a stream to the Unix domain socket `name`, a path, or `@` and an abstract name (Linux only, no file); `ms` becomes the stream's timeout | `NotFound` (no such path), `Refused` (a socket with no listener, or a file that is no socket), `InvalidArgument` (empty, a 0 byte, longer than `kUnixPathMax` = 107 bytes), `NotSupported` (an abstract name on Windows) |
| `ListenUnix` | `function ListenUnix(string_view name, bool replace = false) -> TcpListener throws NetError` | listens on a Unix socket (backlog 128). Listening makes the socket file and closing leaves it; with `replace` an old socket file there is removed first (any other file is left: `AddressInUse`) | `AddressInUse`, `InvalidArgument`, ... |
| `RemoveUnixPath` | `function RemoveUnixPath(string_view path) -> bool` | removes the socket file at `path` (only a socket file: Linux tells one by open(2) refusing it with ENXIO); true when one was removed | |
| `.AttachTls`, `.IsTls`, `.WaitReady` | `unsafe function AttachTls(ref this, unsigned long session, ptr<unsigned long> ops) throws NetError`, `function IsTls(this) -> bool`, `function WaitReady(this, bool write) -> bool throws NetError` | for [okay.tls](#okaytls): a TLS session attached to the stream (its reads and writes then go through it; `Close` sends close_notify); whether one is; a wait for the socket within the timeout (false: it ran out). Async reads and writes do not go through TLS | |
| `BindUdp` | `function BindUdp(Address at) -> UdpSocket throws NetError` | a UDP socket on `at` (port 0: picked) | `AddressInUse`, ... |
| `OpenUdp` | `function OpenUdp(bool v6) -> UdpSocket throws NetError` | a UDP socket not bound yet (IPv4, or IPv6 only): `.Bind(at)` binds it, else its first `SendTo` binds a port the system picks | `NotSupported`, ... |
| `UdpSocket` | `.SendTo(string_view data, Address to) -> unsigned long`, `.ReceiveFrom(ref string out, unsigned long max, ref Address from) -> unsigned long`, `.Bind(Address at)`, `.WaitReadable(long ms) -> bool`, `.SetBroadcast(bool)`, `.SetTimeout(ms)`, `.SetNonBlocking(bool)`, `.LocalAddress()`, `.Handle()`, `.Close()` | one datagram each way; a datagram longer than `max` is cut short (the rest is lost). `WaitReadable`: true when a datagram waits within `ms` (less than 0: no limit), false when the time ran out. `SetBroadcast(true)`: sends to 255.255.255.255 are allowed (LAN discovery). On Windows a UDP socket does not report an earlier datagram's "port unreachable" on a later receive (`SIO_UDP_CONNRESET` off), as on Linux | `MessageTooLong`, `TimedOut`, `InvalidArgument` (a second `Bind`) |
| `Lookup` | `function Lookup(string_view name) -> List<Address> throws NetError` | the addresses of a name (port 0), IPv4 first; an address written as text is itself. Linux: `/etc/hosts`, then `localhost` is loopback (RFC 6761), then DNS queries (UDP, TCP when cut short) to the servers in `/etc/resolv.conf`, our own code (RFC 1035, `okay.net.dns`), no C library. Windows: `GetAddrInfoW`. wasm32 (Experimental): the host's lookup (`Deno.resolveDns`, A then AAAA records) while the module waits; a browser has none (`NotFound`) | `NotFound`, `BadAddress`, `TimedOut` |
| `QueryDns` | `function QueryDns(string_view name, Address server, long ms) -> List<Address> throws NetError` | asks one DNS server for A and AAAA records (follows CNAMEs; replies with the wrong id, question or sender are ignored) | `NotFound` (no such name), `BadReply`, `TimedOut` |
| `NewPoller` | `function NewPoller() -> Poller throws NetError` | a readiness poller: epoll on Linux, `WSAPoll` on Windows | |
| `Poller` | `.Add(long handle, unsigned long token, int interest)`, `.Change(...)`, `.Remove(long handle)`, `.Wait(ref List<Event> out, long ms) -> unsigned long`, `.Wake()`, `.MakeWaker() -> Waker`, `.Close()` | watch sockets (`kReadable`, `kWritable`, or both with `|`); `Wait` fills `out` with what is ready (at most 96; `ms` less than 0: no limit; 0 events: the time ran out or a wake came). **Level-triggered**: a socket is reported again until it is read or written until `WouldBlock`. Add, Change and Remove belong to the waiting thread | `InvalidArgument` (not watched, watched twice, the all-ones token), `Closed` |
| `Event` | `struct Event { unsigned long token; bool readable; bool writable; bool hangup; bool failed }` | one ready socket | |
| `.ReadAsync` | `TcpStream.ReadAsync(unsigned long max) -> async.TaskThrows<string, NetError>` | a task giving up to `max` bytes (`""`: the other end closed); `try await` it in an async function, which then holds no thread while it waits (design note 73.7) | as `Read` |
| `.WriteAsync` | `TcpStream.WriteAsync(string_view data) -> async.TaskThrows<async.Nothing, NetError>` | a task writing all of `data` (copied into it) | as `Write` |
| `.AcceptAsync` | `TcpListener.AcceptAsync() -> async.TaskThrows<TcpStream, NetError>` | a task giving the next connection (a blocking stream) | as `Accept` |
| `ConnectAsync` | `function ConnectAsync(Address to) -> async.TaskThrows<TcpStream, NetError>` | a task giving a connection (connects non-blocking, gives a blocking stream; no time limit of its own) | `Refused`, ... |
| `WhenReady` | `function WhenReady(long handle, int interest) -> async.Task<int>` | the readiness wait under the calls above: a task that ends when the socket is ready for `kReadable` or `kWritable`; its result is the `Event` flags (1, 2, 4 hangup, 8 failed) or a negative error number | |
| `Waker` | `.Wake()` | a copyable value that makes the poller's `Wait` return, from any thread | |
| `NetError` | `public enum NetError` | what went wrong (cases below) | |
| `ErrorText`, `ErrorFromNumber`, `Checked` | as in `okay.os` | | |

`NetError` cases: `Refused`, `TimedOut`, `Reset`, `Aborted`, `BrokenPipe` (a write after the other end closed or after
`ShutdownWrite`), `NotConnected`, `AddressInUse`, `AddressNotAvailable`, `NetworkUnreachable`, `HostUnreachable`,
`NotFound` (a name with no address), `BadAddress`, `BadReply`, `MessageTooLong`, `WouldBlock`, `Closed`, `TooManyOpen`,
`NotAllowed`, `InvalidArgument`, `NotSupported` (for example a machine with no IPv6), `Tls` (okay.tls: a handshake or a
TLS record failed, also an end without close_notify; `tls.LastError()` says why), `Other(int number)`. Windows'
Winsock codes are turned into these first.

An echo over loopback in one thread (the system finishes a connection to a listening socket and keeps what was
written in its buffers, so one thread can play both ends):

```okayscript run
import okay.net

try {
    net.TcpListener server = try net.Listen(net.Loopback4(0))
    net.TcpStream client = try net.Connect(try server.LocalAddress())
    net.TcpStream conn = try server.Accept()
    try client.Write("ping")
    string got = string("")
    try conn.ReadExact(ref got, 4)
    try conn.Write($"{got.AsStr()} pong")
    string back = string("")
    try client.ReadExact(ref back, 9)
    print(back.AsStr())
    net.Address a = try net.ParseAddress("[2001:DB8:0:0:0:0:0:1]:443")
    print(a)
} catch (net.NetError e) {
    print(net.ErrorText(e))
}
```

```output
ping pong
[2001:db8::1]:443
```

One thread serving many connections with a `Poller` (sockets non-blocking, each read until `WouldBlock`):

```okayscript check
module serve
import okay.net

function Serve(ref net.TcpListener server) throws net.NetError {
    net.Poller p = try net.NewPoller()
    try server.SetNonBlocking(true)
    try p.Add(server.Handle(), 0, net.kReadable)
    List<net.TcpStream> conns = List<net.TcpStream>()
    List<net.Event> events = List<net.Event>()
    while (true) {
        try p.Wait(ref events, -1)
        foreach (ev in events) {
            if (ev.token == 0) {
                net.TcpStream c = try server.Accept()
                try c.SetNonBlocking(true)
                try p.Add(c.Handle(), conns.Length() + 1, net.kReadable)
                conns.Push(c)
            } else {
                ref net.TcpStream c = conns.At(ev.token - 1)
                string got = string("")
                unsigned long n = c.Read(ref got, 4096) catch 0
                if (n == 0) {
                    try p.Remove(c.Handle())
                    try c.Close()
                } else {
                    try c.Write(got.AsStr())
                }
            }
        }
    }
}

function main() {
    try {
        net.TcpListener server = try net.Listen(net.Loopback4(7000))
        try Serve(ref server)
    } catch (net.NetError e) {
        print(net.ErrorText(e))
    }
}
```

Why Windows uses `WSAPoll` and not an I/O completion port: a completion port reports finished operations (the
program's buffer is lent to the system meanwhile), not ready sockets; readiness through one needs undocumented driver
calls. `WSAPoll` is documented and reports the same as epoll, at the cost of one pass over the watched sockets per
wait. Connecting with a timeout uses `select` on Windows, because `WSAPoll` before Windows 10 version 2004 does not
report a failed connection. A completion-port backend, and letting `async` code await a socket, are not done yet (stage 14).

## okay.http

File: `okayscript/okay/http.okay`; `import okay.http`. **Implemented** (design note 124) on linux-x64, linux-arm64 and
windows-x64 (Windows checked through the stand-ins, not yet on a real Windows PC); merged. HTTP/1.1 (RFC 9112 and RFC 9110) over `okay.net`'s TCP: a client
(`Get`, `Post`, `Send`), a server (`Serve`, `ServeConnection`), and `Connection` for both sides by hand. Not in the
script VM. **https** is [okay.https](#okayhttps) (the same messages over [okay.tls](#okaytls), 2026-12-12); here an
`https://` URL is refused with `Unsupported`, which says so. **Streamed bodies** (2026-12-12, **Tested and functional**
on linux-x64; Windows through the stand-ins): `Open`/`OpenGet`/`StreamBody` give a `BodyReader` that hands out a response's
body a part at a time, and `WriteRequestHead`/`WriteRequestChunk`/`EndChunks` send a request body in chunks.
**In a browser** (wasm32, 2026-12-12, **Experimental**): `Send`, `Get` and `Post` (and okay.https's) go through the
page's `fetch` (`SendByHost`); what that changes is on [Compiler Commands and Options](Compiler-Commands-and-Options).

Network bytes need not be UTF-8: every cut of a read buffer, a line or a field is a byte range (`ByteRange`), so a read
that ends inside a character, or a field value with stray bytes, does not panic (since 2026-12-12, design note 211;
before, `s[a..b]`'s character check stopped the program: `run/http_split_utf8`).

**What it reads.** Bodies framed by `Content-Length`, by the chunked transfer coding (extensions skipped, trailer
fields read and dropped) or, for a response only, by the end of the connection. No body for a response to `HEAD` or
with status 1xx, 204 or 304. A bare LF ends a line as CRLF does; empty lines before a request line are skipped. The
client passes over interim 1xx responses (but returns 101); the server sends `100 Continue` when a request with a body
asks for it. **Refused** (the messages request-smuggling attacks depend on): white space before a field's `:`, a
request with both `Transfer-Encoding` and `Content-Length`, `Content-Length` values that differ, a transfer coding on
HTTP/1.0 or one other than `chunked` (`Unsupported`), a CR without LF, a control character in a field value, line
folding in a request (in a response it is joined with one space), an HTTP/1.1 request without exactly one `Host`, a
version whose major number is not 1. **Limits:** 8,192 bytes a line, 65,536 a head, 100 fields, and
`Connection.maxBody` bytes a body (16 MiB to start).

**What it writes.** `Content-Length` from the body (none for 1xx and 204; for `HEAD` the length without the body),
a `Date` on responses that have none, `Connection: close` when the connection is to end. Bodies are sent whole;
a `Transfer-Encoding` the program set is taken out. Field names must be tokens and values may not hold control
characters (so a CR LF cannot be slipped into a field).

**Connections.** HTTP/1.1 keeps the connection unless `Connection: close`; HTTP/1.0 closes it unless
`Connection: keep-alive`. `Send` (and so `Get` and `Post`) opens a new connection, asks the server to close it after
the answer, and does not follow redirects. `Serve` takes connections one after another in its thread; for several at
once, accept on your own and give each connection to `ServeConnection` on a thread.

| Name | Signature | What it does |
|---|---|---|
| `Get` | `function Get(string_view url, long ms = 10000) -> Response throws HttpError` | GET `url` on a new connection; `ms` bounds each wait (connecting, each read and write; less than 0: no limit) |
| `Post` | `function Post(string_view url, string_view contentType, string_view body, long ms = 10000) -> Response throws HttpError` | POST `body` with that `Content-Type` |
| `Send` | `function Send(string_view url, own Request r, long ms = 10000) -> Response throws HttpError` | `r` to `url`: the URL gives the target and the `Host` (unless `r` has one); `Connection: close` is added |
| `ParseUrl` | `function ParseUrl(string_view text) -> Url throws HttpError` | `http://host[:port][/path][?query][#fragment]`; host a name, IPv4 or `[IPv6]`. Refused: another scheme, no host, `user@`, a port over 65535, a space, control character or byte over 127 |
| `Url` | `struct Url { host; port; authority; target }` | `host` without brackets, `port` (80 when none), `authority` as written (the `Host` value), `target` the path and query (`/` when empty; no fragment) |
| `Serve` | `function Serve<F: (Request) => Response>(net.TcpListener listener, F handler, unsigned long connections, long ms = 10000) -> unsigned long throws HttpError` | accepts `connections` connections (0: for ever) and serves each in turn; how many requests were answered. Throws only when `Accept` fails |
| `NextRequest`, `Answer` | `function NextRequest(ref Connection c) -> Request?`, `function Answer(ref Connection c, Request q, own Response r) -> bool` | a server's two steps per request (2026-12-12; `ServeConnection` and `router.ServeThreads` are made of them): the next request, or None when the connection is to end (an unreadable request is answered with `StatusFor`'s status first); the answer sent with the Connection field both sides ask for, and whether the connection stays open |
| `ServeConnection` | `function ServeConnection<F: (Request) => Response>(ref Connection c, F handler) -> unsigned long` | answers requests on `c` until it ends; a request it cannot read gets `StatusFor`'s status and the connection is closed |
| `Over` | `function Over(own net.TcpStream stream) -> Connection` | a `Connection` on a TCP stream made by hand |
| `Connection` | `.ReadRequest() -> Request?`, `.WriteResponse(ref Response r, string_view method)`, `.WriteRequest(ref Request r)`, `.ReadResponse(string_view method) -> Response`, `.SetTimeout(ms)`, `.Close()`, `.IsOpen()`, `maxBody`, `.ReadBytes(ref string out) -> bool`, `.WriteBytes(string_view data)` (raw bytes after a 101 answer; 2026-12-12) | one TCP connection's messages, with bytes read ahead kept for the next message. `ReadRequest` gives None when the client closed before a request; `method` says whether the answer has a body (`HEAD`) |
| `StartStream`, `WriteChunk`, `EndStream` | `.StartStream(ref Response r, Request q) -> Stream`, `.WriteChunk(ref Stream s, string_view data)`, `.EndStream(ref Stream s) -> bool` (methods of `Connection`; 2026-12-12) | a response sent in pieces as they are made (server push, long downloads): the head first, then each piece at once; HTTP/1.1 uses the chunked coding (RFC 9112 7.1) and keeps the connection (EndStream gives true unless either side said `Connection: close`), HTTP/1.0 runs the body to the end of the connection, which EndStream closes; HEAD sends the head only; 1xx, 204 and 304 are refused; an empty piece sends nothing; a piece after EndStream is BadMessage |
| `Stream` | `struct Stream`, `.Sent()`, `.Ended()` | a streamed response's state: body bytes sent, whether it ended |
| `Request` | `struct Request { method; target; version; headers; body }`, `.Path()`, `.Query()`, `.KeepAlive()` | `version` 10 or 11; `Path` is the target up to `?`, `Query` after it |
| `NewRequest` | `function NewRequest(string_view method, string_view target) -> Request` | HTTP/1.1, no fields, no body |
| `Response` | `struct Response { status; reason; version; headers; body }` | `reason` `""` is written as `ReasonFor(status)` |
| `NewResponse` | `function NewResponse(int status, string_view body, string_view contentType = "text/plain; charset=utf-8") -> Response` | with a `Content-Type` when the body is not empty |
| `Headers` | `.Add`, `.Set`, `.Remove(name) -> unsigned long`, `.Get(name) -> string_view?`, `.GetAll(name) -> string`, `.Has`, `.CountOf`, `.HasToken(name, token)`, `.Count()`, `.Name(i)`, `.Value(i)` | fields in their order; names compared in any case; `GetAll` joins the lines with `, `; `HasToken` looks in a comma-separated list (`HasToken("Connection", "close")`) |
| `HttpError` | `enum HttpError { Net(net.NetError e), BadUrl(string_view why), BadMessage(string_view why), HeadTooLarge, BodyTooLarge, BadVersion, Unsupported(string_view what) }` | what went wrong |
| `ErrorText` | `function ErrorText(HttpError e) -> string` | `"bad message: white space before a field's ':'"` |
| `StatusFor` | `function StatusFor(HttpError e) -> int` | the status a server answers with: 400, 431, 413, 505, 501, 408 for a timeout, 0 for a failed connection (nothing is sent) |
| `ReasonFor` | `function ReasonFor(int status) -> string_view` | RFC 9110's phrase (`Not Found`), and RFC 6585's for 428, 429, 431; `""` for one it does not name |
| `IsToken`, `IsTokenChar`, `ListHas`, `SameNoCase` | | RFC 9110's token rule, a comma-separated list holding a token, ASCII letters in any case |
| `kMaxLine`, `kMaxHead`, `kMaxFields`, `kDefaultMaxBody` | `public const` | 8192, 65536, 100, 16777216 |
| `Open` | `function Open(string_view url, own Request r, long ms = 10000) -> BodyReader throws HttpError` | `r` sent as `Send` sends it; the response with its body still to read |
| `OpenGet` | `function OpenGet(string_view url, long ms = 10000) -> BodyReader throws HttpError` | GET with the body to read a part at a time |
| `StreamBody` | `function StreamBody(own Connection c, string_view method) -> BodyReader throws HttpError` | the response to a request already written on `c` (which the reader then owns) |
| `BodyReader` | `.head` (the `Response` without its body), `.Read(ref string out, unsigned long max) -> unsigned long`, `.ReadAll(ref string out) -> unsigned long`, `.Done() -> bool`, `.Close()` | `Read` appends up to `max` bytes, **0 only at the body's end**; Content-Length, chunked (sizes, extensions, trailer and CRLFs checked) and to-the-end bodies; never more than one read held. The same limits: a Content-Length over `maxBody` is refused at once, a chunked or to-the-end body once the bytes handed out pass it (`BodyTooLarge`); each wait ends after the timeout (`Net(TimedOut)`). `Close` stops early (closes the connection) |
| `.ReadResponseHead` | `Connection.ReadResponseHead(string_view method, ref bool hasBody) -> Response` | the status line and fields only (`ReadResponse`'s rules); `hasBody` says whether a body follows |
| `.WriteRequestHead`, `.WriteRequestChunk`, `.EndChunks` | `Connection.WriteRequestHead(ref Request r)`, `.WriteRequestChunk(string_view data)`, `.EndChunks()` | a streamed upload: the head with `Transfer-Encoding: chunked` (HTTP/1.1 only), each chunk (empty data sends nothing), the last chunk |
| `PrepareRequest` | `function PrepareRequest(ref Request r, Url u)` | what `Send` does to `r` for `u` (target, `Host`, `Connection: close`), for a connection made elsewhere (okay.https) |

A request and its answer over loopback in one thread (the system keeps what one end writes in its buffers, so one
thread can be both client and server):

```okayscript run
module greet
import okay.net
import okay.http

function Dial(ref net.TcpListener server) -> net.TcpStream throws http.HttpError {
    try {
        return try net.Connect(try server.LocalAddress())
    } catch (net.NetError e) {
        throw http.HttpError.Net(e)
    }
}

function Take(ref net.TcpListener server) -> net.TcpStream throws http.HttpError {
    try {
        return try server.Accept()
    } catch (net.NetError e) {
        throw http.HttpError.Net(e)
    }
}

function main() {
    try {
        net.TcpListener server = net.Listen(net.Loopback4(0)) catch net.TcpListener()
        http.Connection client = http.Over(try Dial(ref server))
        http.Connection side = http.Over(try Take(ref server))

        http.Request q = http.NewRequest("POST", "/greet?lang=en")
        q.headers.Add("Host", "localhost")
        q.body = string("Ada")
        try client.WriteRequest(ref q)

        http.Request got = try side.ReadRequest() ?? http.Request()
        print($"{got.method.AsStr()} {got.Path()} {got.Query()} {got.body.AsStr()}")
        http.Response r = http.NewResponse(200, $"hello, {got.body.AsStr()}".AsStr())
        try side.WriteResponse(ref r, got.method.AsStr())

        http.Response answer = try client.ReadResponse("POST")
        print($"{answer.status} {answer.reason.AsStr()}: {answer.body.AsStr()}")
        print(answer.headers.Get("content-length") ?? "none")

        http.Url u = try http.ParseUrl("http://[::1]:8080/a?b#c")
        print($"{u.host.AsStr()} {u.port} {u.target.AsStr()}")
        http.Url bad = try http.ParseUrl("https://example.com/")
    } catch (http.HttpError e) {
        print(http.ErrorText(e).AsStr())
    }
}
```

```output
POST /greet lang=en Ada
200 OK: hello, Ada
10
::1 8080 /a?b
not supported: https here: import okay.https (https.Get, https.Send) for TLS
```

A large body read a part at a time (`body` holds at most 4,096 bytes at once):

```okayscript check
module download
import okay.http

function main() throws http.HttpError {
    http.BodyReader r = try http.OpenGet("http://127.0.0.1:8080/big.bin", 10000)
    print(r.head.status)
    unsigned long total = 0
    string body = string("")
    while (try r.Read(ref body, 4096) > 0) {
        total = total + body.Length()
        body.Clear()
    }
    print($"{total} bytes")
}
```

## okay.tls

File: `okayscript/okay/tls.okay` (design note 198); `import okay.tls`. TLS 1.2 and 1.3, client **and** server, over
`okay.net`'s streams, through the system's OpenSSL (`libssl.so.3` or `libssl.so.1.1`) loaded while the program runs:
OkayScript never implements TLS or a cipher itself (the owner allowed third-party code for cryptography only,
2026-12-12). **Status:** **Tested and functional** on linux-x64 (`okayscript/native/tests/tls/run_tls.sh`: OkayScript
servers and clients, and `openssl s_server` as an independent server, with a test CA made for the run); linux-arm64:
programs refused (it loads a library, OS2040). **Windows: Implemented but untested** (2026-12-12, branches `local/okayscript-web-3` and `-web-4`): SChannel, the
system's own TLS (secur32.dll, loaded on first use), for clients and servers. `Connect` and `StartClient` run
InitializeSecurityContextW's handshake on the socket, `NewServer`/`StartServer`/`Accept` AcceptSecurityContext's; then
okay.net's SChannel record layer (EncryptMessage, DecryptMessage, TLS 1.3's post-handshake messages taken through the
handshake step) carries the bytes, so https, wss and every protocol on okay.net work the same. TLS 1.3 or 1.2 through
SCH_CREDENTIALS (SSL 2 and 3, TLS 1.0 and 1.1 turned off), or TLS 1.2 through SCHANNEL_CRED on a Windows older than
10 1809. A client always has the server checked by SChannel (SCH_CRED_AUTO_CRED_VALIDATION: the system's store and the
host name, which also goes in SNI); `ClientConfig`'s CA file and folder are refused on Windows (never a silent fall back
to the system store); a refusal names SChannel's code (`SEC_E_UNTRUSTED_ROOT`, `SEC_E_WRONG_PRINCIPAL`...) in
`LastError()`. **On Windows `NewServer(certFile, keyFile)` takes a PFX (PKCS #12) file and its password** (SChannel
takes a certificate with its key from the system, not PEM files; the key goes into the user's key store as
PFXImportCertStore does). Built for windows-x64 and checked as PE files (`run/tls_builds`); `run/tls_windows` (a server
and a client on one machine: a page, 200,000 bytes, a refused host name) runs on a real Windows runner in
`.github/workflows/okaycodegen-run.yml` with a test certificate that job makes, but has **not run yet**; the Windows
stand-ins load no libraries, so they only show the refusal.
**wasm32: Experimental** (tested in headless Chromium with the test's own TLS host, not yet on
Deno): `Connect` and `StartClient` hand the handshake to the host (`Deno.startTls` on the loader's socket, with the
host's trusted authorities; a `ClientConfig` CA file or folder is refused, a page cannot read files), and Read and Write
then go through it (`okayscript/native/tests/wasm/tls/`: a verified connection, STARTTLS after a plain-text step, a
wrong name refused); the server side (`NewServer`, `StartServer`, `Accept`) throws `Tls`.

The client follows the engine's client (TLS 1.2 or newer; SNI; the chain verified against the system's CA store, or
`ClientConfig`'s CA file and folder, or `SSL_CERT_FILE`/`SSL_CERT_DIR`, a file that cannot be loaded being an error,
never a fallback; the host name or IP address always checked, no partial wildcards; a verified peer certificate required
after the handshake). **There is no way to turn verification off.** The server: TLS 1.2 or newer, a PEM chain and its
key (checked to match); no client certificates. A failure is `net.NetError.Tls`, and `tls.LastError()` gives the
library's reason and, for a certificate, its verification error. After the handshake the stream is still a
`net.TcpStream`: `Read`, `Write`, timeouts and `Close` (which sends close_notify) go through TLS, so any protocol on
okay.net gets TLS the same way (STARTTLS: `StartClient` on a connection that spoke plain text first). Not async.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Connect` | `function Connect(string_view host, unsigned short port, long ms = 10000, ClientConfig cfg = ClientConfig()) -> net.TcpStream throws net.NetError` | a verified TLS connection (`ms` per step and as the stream's timeout) | `Tls`, `TimedOut`, the connection's errors |
| `StartClient` | `function StartClient(ref net.TcpStream s, string_view host, ClientConfig cfg = ClientConfig()) throws net.NetError` | an open connection made a TLS client one, verified for `host` (a name or an address); closed on failure | `Tls`, `TimedOut` |
| `ClientConfig` | `struct ClientConfig { public string caFile; public string caDir }` | the CAs to trust instead of the system's (empty: the environment's, else the system's) | |
| `NewServer` | `function NewServer(string_view certFile, string_view keyFile) -> Server throws net.NetError` | a server context from a PEM chain and its key | `Tls` (missing file, key that does not match) |
| `StartServer` | `function StartServer(ref net.TcpStream s, Server server) throws net.NetError` | an accepted connection made a TLS server one; closed on failure | `Tls`, `TimedOut` |
| `Accept` | `function Accept(net.TcpListener listener, Server server, long ms = 10000) -> net.TcpStream throws net.NetError` | the next connection, its handshake done | `Tls` (that client only: accept again) |
| `Server` | `.IsOpen() -> bool`; `Close(ref Server)` | a context any number of threads may use; `Close` frees it | |
| `LastError` | `function LastError() -> string` | this thread's last TLS failure in the library's words | |

## okay.https

File: `okayscript/okay/https.okay` (design note 198); `import okay.https`. okay.http's messages over okay.tls: the
same rules, limits and streamed bodies, with `https://` URLs (port 443 when none is written). **Status** as okay.tls.

| Name | Signature | What it does |
|---|---|---|
| `Get`, `Post`, `Send` | `function Get(string_view url, long ms = 10000, tls.ClientConfig cfg = tls.ClientConfig()) -> http.Response throws http.HttpError` | as okay.http's, over a verified TLS connection; a refused server is `Net(Tls)` |
| `Open`, `OpenGet` | `function OpenGet(string_view url, long ms = 10000, tls.ClientConfig cfg = tls.ClientConfig()) -> http.BodyReader throws http.HttpError` | the body read a part at a time |
| `Serve` | `function Serve<F: (http.Request) => http.Response>(net.TcpListener listener, tls.Server server, F handler, unsigned long connections, long ms = 10000) -> unsigned long throws http.HttpError` | an HTTPS server: each connection's handshake, then `http.ServeConnection`; a client whose handshake fails is passed over |
| `ParseUrl` | `function ParseUrl(string_view text) -> http.Url throws http.HttpError` | an `https://` URL's parts |
| `Secure` | `function Secure(ref net.TcpStream s, tls.Server srv) -> bool` | an accepted connection made TLS (the server's side); false when the handshake failed. For `router.Site.Prepare`, so `router.ServeThreads` serves HTTPS on its worker threads (and a WebSocket upgrade there is `wss://`): `function Prepare(this, ref net.TcpStream s) -> bool { return https.Secure(ref s, srv) }` with `srv` a field of the site. Tested by `tests/tls/wss_threads` (3 workers: a page over https, 4 `wss://` clients through `okay.http.websocket.client`, a client that trusts another CA refused) |
| `ConnectTls` | `function ConnectTls(string_view host, unsigned short port, long ms = 10000, tls.ClientConfig cfg = tls.ClientConfig()) -> net.TcpStream throws http.HttpError` | a verified TLS connection to `host`, through the proxy `ProxyFor` gives when there is one, else straight; what every client call here and `wss://` use |
| `ProxyFor`, `Bypassed` | `function ProxyFor(string_view host) -> string`, `function Bypassed(string_view host, string_view list) -> bool` | the proxy for `host`: `https_proxy` or `HTTPS_PROXY` (the lower-case name wins when both are set), unless `no_proxy`/`NO_PROXY` names the host: `*`, a name (that host and every name under it; a leading `.` and a `:port` are ignored), an address (exactly), or an address block such as `10.0.0.0/8` or `fd00::/8` (CIDR: a host given as an address inside it; `net.ParsePrefix` and `net.Address.Within`) |
| `Tunnel` | `function Tunnel(string_view proxyUrl, string_view host, unsigned short port, long ms) -> net.TcpStream throws http.HttpError` | RFC 9110 9.3.6: a TCP connection to the proxy (`http://[user:password@]host[:port]` or `host:port`; port 80 when none), `CONNECT host:port`, a 2xx answer, then the connection carries the bytes to `host`. `Proxy-Authorization: Basic` only when the URL has user information (percent-decoded); the credentials are wiped from memory after sending and never put in an error. A refusal is `http.HttpError.ProxyRefused(status)` (407: credentials needed). Tested by `tests/tls/https_proxy` against a CONNECT proxy written in OkayScript (credentials, 407, `NO_PROXY`, a bad proxy URL) |

Network bytes are cut by byte ranges (`ByteRange`), never `s[a..b]` (which checks character boundaries), in okay.https,
okay.http's web modules and the WebSocket client, as in okay.http itself: a read that ends inside a UTF-8 character or a
field with a stray byte does not panic (`tests/tls/https_split_utf8`: a character split between two TLS records).

okay.tls ignores SIGPIPE once its library is loaded (OpenSSL writes with write(2); a peer that closed would otherwise end
the program), so a failed write is an error of that connection.

```okayscript check
module secure
import okay.net
import okay.http
import okay.https
import okay.tls

function main() throws net.NetError {
    tls.Server srv = try tls.NewServer("cert.pem", "key.pem")
    net.TcpListener l = try net.Listen(net.Any4(8443))
    https.Serve(l, srv, (http.Request q) => http.NewResponse(200, "hello over TLS"), 0, 10000) catch 0
}
```

## okay.http's web modules

Files: `okayscript/okay/http/*.okay`; `import okay.http.router` and the rest. **Implemented** (2026-12-12, branch
`local/okayscript-web`, not merged yet; design record `docs/design/okayscript_web.md`): what a web back end needs on top of
`okay.http`, each our own code written from the standard named. Tested on linux-x64 (`tests/run/http_*.okay`), and by the
test run on the linux-arm64 simulator and the windows-x64 stand-ins; not on a real Windows PC. Not in the script VM.
Cryptography comes from `okay.crypto` (rule 18: libsodium and the system's libcrypto, never our own): the WebSocket
accept value's SHA-1 and a client's masking keys, session ids and tokens from the secure random source, Argon2id
password storage, constant-time comparison. `okay.http.auth`, `okay.http.session` and `okay.http.websocket.client`
import it, so a linux-x64 program using them is hosted (it loads libraries) and they are tested on linux-x64 only (the
Windows stand-ins load no libraries; not run on a real Windows PC); `okay.http.websocket` itself does not, so a server
that frames messages stays a static program.

| Module | Names | What it does |
|---|---|---|
| `okay.http.form` | `Parse(input) -> Values`, `Encode(Values) -> string`, `Values` (`.Get(name) -> string_view?`, `.GetAll`, `.Has`, `.GetLong(name, fallback)`, `.Add`, `.Count`, `.Name(i)`, `.Value(i)`, `cut`), `Segments(path, ref List<string>) -> bool`, `kMaxPairs` | query strings and form bodies, WHATWG URL 5.1 and 5.2 (`+` a space, a bad `%` kept); at most 1,000 pairs (`cut` says more were dropped); `Segments` decodes a path and refuses `.`, `..`, `%2F` and `%00` in a segment |
| `okay.http.pattern` | `Parse(pattern, ref List<string> parts) -> bool`, `Matches(parts, segments, ref Params p) -> bool`, `Params` (`.Get(name) -> string_view?`, `.Count()`) | the path patterns `okay.http.router` (on the server) and `okay.web.route` (in the browser) share: words matched exactly, `:name` for one segment, a last `*name` for the rest joined with `/`; `Parse` refuses a pattern that is not a path, an empty name or a `*name` before the end. `router.Params` is a type alias of `pattern.Params` |
| `okay.http.cookie` | `Read(headers) -> Jar` (`.Get`, `.Has`, `.Count`), `ReadLine(ref Jar, line)`, `SetCookie` (`name`, `value`, `path`, `domain`, `maxAge`, `expiresUnix`, `secure`, `httpOnly`, `sameSite`), `New(name, value)`, `Remove(name, path = "/")`, `Text(SetCookie) -> string throws HttpError`, `Add(ref Headers, SetCookie) throws HttpError`, `SameSite { Unset, Strict, Lax, None }`, `IsCookieOctet`, `IsCookieValue` | RFC 6265: reading is lenient (a bad pair is skipped), writing strict (a name that is not a token, a value with `;`, CR or LF, or SameSite=None without Secure is refused) |
| `okay.http.router` | `interface Site` also has `Prepare(this, ref net.TcpStream) -> bool` (default true: each accepted connection before it is read; `https.Secure` makes it TLS); `Router` (`.Add(method, pattern, own handler) -> bool`, `.Handle(request) -> Response`, `.Before(own step)`, `.After(own step)`, `.NotFound(own handler)`), `Params` (`.Get(name)`), `Json<T>(status, value)`, `ReadJson<T>(request) -> T throws json.ReadError`, `JsonError(status, message)` | patterns with `:name` and a last `*rest`; first match wins; 405 with `Allow` when only other methods match; HEAD served by a GET route; a bad path 400; `Before` steps (`(Request) => Response?`) may answer early, `After` steps (`(Request, Response) => Headers`) add fields to every answer; **`ServeThreads(listener, Site site, workers, connections, ms = 10000, maxBody = kDefaultMaxBody) -> unsigned long throws HttpError`** serves with `workers` threads, each with its own Router from `site.Routes(ref out)`; `interface Site { Routes(this, ref Router out); Direct(this, Request, ref Connection) -> bool }` is a `shareable class` (its state behind `sync` types), and `Direct` may answer a request on the connection itself (Server-Sent Events, a WebSocket upgrade); `StreamTopic(this, Request) -> string?` and `Adopt(this, Request, own Connection, own Stream, topic)` hand an event stream to the site (an `sse.Hub`) after its head is sent, so the worker is free again |
| `okay.http.limit` | `Limiter(perSecond, burst, maxKeys)` (`.Allow(key, nowMs) -> bool`, `.RetryAfterMs(key, nowMs)`, `.DropFull(nowMs)`, `.Keys()`, `refusedFull`) | token buckets per key; the clock is passed in; a full table drops buckets that are full again and otherwise refuses new keys |
| `okay.http.files` | `Serve(root, urlPath, request) -> Response`, `SafePath(root, urlPath, ref string) -> bool`, `TypeFor(name)`, `ETagFor(size, modifiedNs)`, `NoneMatchHas(list, etag)`, `kMaxFile` | static files under `root` only (hidden files, `..`, `\` and `:` refused), a folder's index.html, Content-Type, weak ETag, Last-Modified, 304, 405 for other methods, 413 over 64 MiB |
| `okay.http.auth` | `Credentials(headers, scheme) -> string_view?`, `Bearer(headers) -> string_view?`, `Basic(headers, ref user, ref password) -> bool`, `Challenge(scheme, realm) -> Response throws HttpError`; `HashPassword(password) -> string throws crypto.CryptoError`, `CheckPassword(string? stored, password) -> PasswordCheck throws crypto.CryptoError` (`PasswordCheck { Wrong, Right, RightRehash }`), `NewToken(bytes = 32) -> string throws crypto.CryptoError`, `SameSecret(given, want) -> bool`, `kMaxPassword` | RFC 9110 11, RFC 6750 2.1, RFC 7617. Passwords as Argon2id strings with their own salt (`crypto.PasswordHash`); `CheckPassword(None, ..)` (no such account) takes as long as a real check, so the timing does not tell which accounts exist; `RightRehash` says to store a new hash; `NewToken` is base64url of secure random bytes (43 characters for 32 bytes); `SameSecret` compares in constant time (`crypto.Equal`) and is false when it cannot compare. **Implemented**, tested on linux-x64 |
| `okay.http.session` | `Store<T: Copying>(idleMs, maxAgeMs, maxSessions)` (`.Create(own data, nowMs) -> string?`, `.Renew(oldId, own data, nowMs) -> string?`, `.Get(id, nowMs) -> T?`, `.Put`, `.Remove`, `.Sweep`, `.Count`), `Cookie(name, id, maxAgeMs, secure) -> cookie.SetCookie`, `kIdLength` | sessions in memory with idle and absolute timeouts and a bounded table; the store makes each id (`auth.NewToken`: 256 secure random bits, 43 characters), the program cannot choose it; `Renew` gives a new id on sign-in (against session fixation); `Create` is None when the store is full or the random source failed. **Implemented**, tested on linux-x64 |
| `okay.http.sse` | `Start(ref Connection, Request) -> http.Stream`, `Send(ref Connection, ref http.Stream, Event)`, `KeepAlive(ref Connection, ref http.Stream)`, `Event { name; data; id; retryMs }`, `Message(data) -> Event`, `Text(Event) -> string throws HttpError`, `LastEventId(Request)`, `Wants(Request)` | Server-Sent Events (WHATWG HTML 9.2): a 200 `text/event-stream` answer kept open, each event sent at once as `id:`, `event:`, `retry:` and one `data:` line per line of the data; a comment line keeps an idle stream open; a reconnecting browser's `Last-Event-ID`; an event name or id with a line break is refused; **`Hub(writeTimeoutMs)`** (a `shareable class`: `.Add(own Connection, own Stream, topic)`, `.Publish(topic, Event) -> unsigned long`, `.KeepAlive()`, `.Count()`, `.CloseAll()`) keeps streams open with no thread waiting on them: a worker hands the connection over and serves other requests, any thread publishes to a topic ("" for all), a write that fails or times out drops that stream |
| `okay.http.dev` | `Server(folder, pollMs, api = 0)` (a `shareable class`, a `router.Site` for `router.ServeThreads`), `WithReload(page) -> string`, `Snapshot(folder) -> string`, `kReloadPath`, `kReloadScript` | a development server: the folder's files with no caching, HTML pages given a small script that opens an EventSource on `/__reload`, whose Server-Sent Events stream sends `reload` once a file under the folder was added, removed or changed; the page then reloads itself. `okayscript serve` runs it ([Compiler Commands](Compiler-Commands-and-Options#okayscript-serve)). With `api` (a port), requests to `/api` and `/api/...` are forwarded to the back end on 127.0.0.1 at that port (`Forward(request, port, ms) -> Response`: hop-by-hop fields taken out, RFC 9110 7.6.1; 502 when it cannot be reached; `IsApi(path)`). **`Backend(compiler, source, exe, own args)`** (`.Start() -> bool`, `.Check() -> bool`, `.IsRunning()`, `.Stop()`, `lastError`, `builds`): an OkayScript back end built with the compiler and started; `Check` (call it every few hundred ms) rebuilds and restarts it when a file under its folder changed, and a change that does not build keeps the old one running with the compiler's message in `lastError` (test `tests/web_dev/run_dev.sh`, linux-x64). **`Frontend(compiler, source, site, depsFile)`** (`.Build() -> bool`, `.Check() -> bool`, `lastError`, `builds`; **Experimental**, branch `claude/okayscript-web-9`, in review): an OkayScript front end built for wasm32 into the site folder (`--site`, `--no-threads`), and built again by `Check` when one of its own source files changed (the list the compiler writes with `--deps` to `depsFile`); the new module in the folder reloads the pages (`okayscript serve --app`; test `tests/wasm/hotreload`, headless Chromium). `SnapshotFiles(paths) -> string`: each file's size and change time, to compare. |
| `okay.http.multipart` | `Read(request) -> Form throws HttpError`, `Parse(body, boundary) -> Form throws HttpError`, `Form` (`.Get(name) -> Part?`, `.Value(name, fallback) -> string`, `.Count()`, `parts`), `Part { name; filename; isFile; contentType; body }`, `Parameter(value, name) -> string?`, `BaseName(name)`, `Attachment(filename) -> string`, `kMaxParts`, `kMaxPartHead` | file uploads (RFC 7578 on RFC 2046's multipart syntax): parts with their field name, file name (any folder part taken off), type and bytes; at most 100 parts and 8 KiB of fields a part; a broken body is BadMessage. `Attachment` writes a download's Content-Disposition (RFC 6266; a non-ASCII name also as `filename*=UTF-8''...`, RFC 8187) |
| `okay.http.websocket` | `CheckUpgrade(request) -> string throws WsError`, `Refusal(WsError) -> Response`, `AcceptInput(key)`, `AcceptValue(sha1Digest)`, `UpgradeResponse(accept, protocol)`, `EncodeFrame(ref out, opcode, payload, fin, masked, maskKey)`, `ClosePayload(code, reason)`, `Decoder` (`.Feed`, `.Next(ref Frame) -> bool`), `Assembler` (`.Feed`, `.Next(ref Message) -> bool`, `.TakePending()`, `masking`, `.AddMaskKeys`, `.MaskKeysLeft`), `Socket` (`.Read() -> Message`, `.ReadSome(ref Message) -> bool`, `.SendText`, `.SendBinary`, `.Ping`, `.Close(code, reason)`, `.AddMaskKeys`), `Over(own http.Connection) -> Socket`, `OverClient(own http.Connection) -> Socket`, `Socket.ReadReady(readOnce, ref List<Message>) -> bool`, `Socket.Handle()`, **`Hub(writeTimeoutMs)`** (a `shareable class`: `.Add(own Socket, topic) -> id`, `.Wait(ref List<Incoming>, ms) -> bool`, `.Send(id, text) -> bool`, `.Publish(topic, text) -> unsigned long`, `.Close(id, code, reason)`, `.Count()`, `.Stop()`, `.IsOpen()`), `Incoming { id; message }`, `IsSendableCloseCode`, `WsError` (with `Unavailable(why)`), `ErrorText`, `kText` and the other opcodes | RFC 6455: the handshake checked; frames with masking, shortest lengths, no reserved bits; fragments joined with control frames between; pings answered; close codes checked and echoed; Text checked as UTF-8; protocol errors close with 1002, 1007 or 1009. A server makes the accept value with `websocket.AcceptValue(try crypto.Sha1(websocket.AcceptInput(key).AsStr()))`; inside `router.Site.Direct`, `websocket.Over(c.Release())` keeps the worker's connection (`http.Connection.Release` moves it out). **Implemented**: tested end to end with a real handshake (`http_websocket_e2e`: RFC 6455's example key, a client written by hand and 6 clients through `Dial` on 3 server threads). **`Hub`** keeps idle sockets with no thread each: a worker answers the upgrade and hands the socket over (`hub.Add(websocket.Over(c.Release()), topic)`); ONE thread loops on `hub.Wait`, which waits on `net.Poller` (epoll on Linux, WSAPoll on Windows) for every socket at once and gives the messages that came (pings answered inside; a socket that ended gives a Close message, code 1006 when it ended without a Close frame); any thread sends to one socket or publishes to a topic; a write that fails or times out drops the socket. Tested with 300 clients on 2 workers and 1 hub thread (`http_ws_hub`, linux-x64; 50 runs, no failure) |
| `okay.http.websocket.client` | `Dial(url, protocol = "", ms = 10000, tls.ClientConfig cfg) -> Client throws websocket.WsError`, `Client` (`.Read() -> websocket.Message`, `.SendText`, `.SendBinary`, `.Ping`, `.Close(code, reason)`, `.IsOpen()`, `.SetTimeout(ms)`, `socket`), `ExpectedAccept(key)`, `NewKey()`, `CheckAnswer(response, key, protocol) -> int`, `Problem(int)` | a WebSocket client (RFC 6455 4.1): `ws://` and `wss://` (over `okay.tls`, the server's certificate verified) URLs, a fresh 16-byte key, the answer checked (101, Upgrade, Connection, the accept value, no extension, the subprotocol asked for), every frame masked with keys from `crypto.RandomBytes`. **Implemented**, tested on linux-x64 (`ws://`), and `wss://` against a `router.ServeThreads` HTTPS server (`tests/tls/wss_threads`); `wss://` goes through `HTTPS_PROXY` as okay.https does |
| `okay.validate` (`okayscript/okay/validate.okay`) | `Check<T>(value) -> List<Problem>`, `Valid<T>(value) -> bool`, `Describe(problems) -> string`, `Problem { field; rule; message }`, attributes `@range(lo, hi)`, `@length(lo, hi)`, `@nonblank`, `@oneof("a,b")`, `@pattern("regex")`, `@nested`; `interface Rules { CheckAll(this, ref List<Problem> out) }`, `Add(ref out, field, rule, message)`; `router.Invalid(problems) -> Response` | rules declared on a message's fields (W5), read while compiling with okay.meta: a number from lo to hi, a string's characters (not bytes) or a List's items from lo to hi, a string with more than spaces, one of the listed words, a string the whole of which a regular expression matches (okay.regex; a pattern that does not compile is a problem of its own); a rule on a field of a type it does not fit is a compile error at that field; a problem names the field by its JSON key; `router.Invalid` answers 422 with `{"error", "problems": [...]}`. Tested on all three targets (`tests/run/validate_rules`). Rules across fields are code: a type that lists `validate.Rules` writes `CheckAll`, which `Check` calls after the field rules (a password and its repeat, a start before an end). A field marked `@nested` (a struct, or a List of structs) is checked inside; its problems are named `parent.child` and `parent[2].child`, those of its `CheckAll` too |
| `okay.json.typescript` | `Contract` (`.Text()`, `.Count()`), `Declare<T>(ref Contract)`, `TypeOf<T>(ref string, ref Contract)` | TypeScript declarations of the JSON `okay.json` writes: `boolean`, `number`, `string`, `T[]`, `Record<string, T>`, `T \| null`, enum unions (numbers, or names with `@json(names)`), interfaces keyed as `@json` says; so a TypeScript front end uses the back end's message types |

`http.Connection` also has `ReadBytes(ref out) -> bool` and `WriteBytes(data)` (the bytes after a `101 Switching
Protocols`, which `websocket.Over` uses), `Release() -> Connection` (the connection moved out, this one left closed: a
`router.Site.Direct` handler keeps the connection it was lent), and `text.PercentDecode` takes `keepBad` (WHATWG's lenient decoding, natively and
in the script VM).

A small REST API, answered without a network (`Router.Handle` is what `http.Serve` calls for each request):

```okayscript run
import okay.http
import okay.http.form
import okay.http.router
import okay.json

struct Score : json.Fields {
    public string player
    public long points
}

router.Router r = router.Router()
r.Add("GET", "/scores/:player", own (http.Request q, router.Params p) => {
    form.Values query = form.Parse(q.Query())
    return router.Json(200, Score { player = string(p.Get("player") ?? ""), points = query.GetLong("bonus", 0) + 10 })
})
r.Before(own (http.Request q) => if (q.headers.Has("X-Blocked")) router.JsonError(403, "blocked") else None)
print(r.Handle(http.NewRequest("GET", "/scores/ada?bonus=5")).body)
print(r.Handle(http.NewRequest("DELETE", "/scores/ada")).status)
http.Request blocked = http.NewRequest("GET", "/scores/ada")
blocked.headers.Add("X-Blocked", "1")
print(r.Handle(blocked).body)
```

```output
{"player":"ada","points":15}
405
{"error":"blocked"}
```

Cookies, a rate limit and the TypeScript form of a message:

```okayscript run
import okay.http
import okay.http.cookie
import okay.http.limit
import okay.json
import okay.json.typescript as ts

struct Score : json.Fields {
    public string player
    public List<long> rounds
    public bool? won
}

http.Headers h = http.Headers()
h.Add("Cookie", "theme=dark; sid=abc")
print(cookie.Read(h).Get("sid") ?? "none")
cookie.SetCookie c = cookie.New("sid", "abc")
c.httpOnly = true
c.path = string("/")
print(cookie.Text(c) catch string("refused"))

limit.Limiter l = limit.Limiter(1.0, 2.0, 100)
print($"{l.Allow("ada", 0)} {l.Allow("ada", 0)} {l.Allow("ada", 0)} {l.Allow("ada", 1000)}")

ts.Contract contract = ts.Contract()
ts.Declare<Score>(ref contract)
print(contract.Text())
```

```output
abc
sid=abc; Path=/; HttpOnly
true true false true
// Generated from OkayScript types by okay.json.typescript. Do not edit; change the OkayScript types.
export interface Score {
  player: string;
  rounds: number[];
  won: boolean | null;
}

```

An event as Server-Sent Events writes it (what `sse.Send` puts in one chunk of the stream that `sse.Start` began):

```okayscript run
import okay.http.sse

sse.Event e = sse.Event { name = string("income"), data = string("gold 5\nwood 2"), id = string("41"), retryMs = -1 }
print(sse.Text(e) catch string("refused"))
print(sse.Text(sse.Event { name = string("a\nb"), data = string(""), id = string(""), retryMs = -1 }) catch string("refused"))
```

```output
id: 41
event: income
data: gold 5
data: wood 2


refused
```

The reference application that uses them all is `examples/okayscript_web/notes/` (an OkayScript REST server and static
page, with a front end in HTML, CSS and type-checked JavaScript using the generated declarations).

## okay.html

File: `okayscript/okay/html.okay`; `import okay.html`. **Implemented** (2026-12-12, branch `local/okayscript-web`, not
merged yet; stage W4 of `docs/design/okayscript_web.md`): HTML pages built as values and written out safely, for pages
made on the server. Text and attribute values are escaped as the WHATWG HTML standard's serialisation (13.3) does;
element and attribute names are checked; event-handler attributes (`on...`), `javascript:` and `vbscript:` URLs (as a
browser reads them: spaces, tabs, newlines and case do not hide them) and `data:` URLs other than a picture's, sound's or
video's `src` are refused; void elements take no children; `script` and `style` hold raw text, refused when it holds
their own end tag. A refused call changes nothing and adds 1 to `refused`. Tested on linux-x64, the linux-arm64
simulator and the windows-x64 stand-ins (`tests/run/html_page`). Not in the script VM.

| Name | Signature | What it does |
|---|---|---|
| `Page` | `struct Page`, `.Root() -> long`, `.Add(parent, tag) -> long`, `.Text(element, s) -> bool`, `.Set(element, name, value) -> bool`, `.Flag(element, name) -> bool`, `.Render() -> string`, `.RenderNode(n) -> string`, `.Count()`, `refused` | a tree whose root is `<html>` (node 0); `Add` gives the new element's number (-1 refused); `Render` writes `<!DOCTYPE html>` and the tree, `RenderNode` one element and what is under it |
| `AddText`, `Insert` | `.AddText(parent, tag, s) -> long`, `.Insert(parent, Page part, long node) -> long` | templates and components (W4): a template is a function that adds its piece to a page (`AddText` makes an element with escaped text in one call); a component builds its piece in a `Page` of its own and any page copies it in with `Insert` (refused where `Add` or `Text` would refuse it) |
| `Style` | `struct Style`, `.Rule(selector) -> long`, `.Set(rule, property, value) -> bool`, `.Render() -> string`, `refused`; `Page.AddStyle(parent, Style) -> long`, `Page.SetStyle(element, property, value) -> bool`; `GoodSelector`, `GoodProperty`, `GoodCssValue` | CSS built as values: a selector may not hold `{`, `}`, `;`, `@`, `<` or `</` and keeps its quotes, brackets and parentheses balanced; a property is letters, digits and `-` (custom `--name` too; `behavior` and `-moz-binding` refused); a value may not hold `;`, braces, `<`, `>`, `\`, `!` but a final `!important`, `expression(`, `javascript:` or `vbscript:`, and each `url(...)` must be a URL an image may load (no `data:`). Refused calls change nothing and count in `refused`. `AddStyle` writes the sheet into a `<style>` element, `SetStyle` one declaration into an element's `style` attribute |
| `Mark`, `State`, `ScriptSafeJson` | `Page.Mark(element, component, key) -> bool`, `Page.State(parent, id, json) -> long`, `function ScriptSafeJson(string_view json) -> string` | the server's half of hydration (W12): a component's root marked (`data-okay-component`, `data-okay-key`) and the state a front end starts from as `<script type="application/json" id="...">`, with `<`, `>`, `&`, U+2028 and U+2029 written as JSON escapes so the text can never end the element. The browser's half is `okay.web.hydrate` (wasm32) |
| `AppendText`, `AppendAttr`, `Escape` | `function AppendText(ref string out, string_view s)`, `function AppendAttr(ref string out, string_view s)`, `function Escape(string_view s) -> string` | text escaped for between tags (`& < >` and U+00A0) or for a double-quoted attribute value (`& "` and U+00A0) |
| `Bind`, `BindAttribute` | `Page.Bind(element, field) -> bool`, `Page.BindAttribute(element, attribute, field) -> bool` | reactive state (W12): the element shows the field `field` of its component's state as its text (`data-okay-field`) or in one attribute (`data-okay-attr="attribute:field"`), so `okay.web.hydrate`'s `Patch` sets it when the field changes in the browser. The component still writes the text or attribute itself. A field name is an ASCII letter or `_` then letters, digits and `_` (`GoodField`); an `on...` attribute is refused |
| `KeyedList` | `Page.KeyedList(element, name) -> bool` | keyed lists (W12; **Experimental**, merged #1785): the element marked as the container of the list `name` (`data-okay-list`); its children are the items, each a component root marked with `Mark` (the key tells one item from another). The browser's half is `okay.web.hydrate`'s `Keyed`. `name` is checked as an element name is |
| `Children`, `TagOf`, `TextOf`, `Attributes`, `AttributeName`, `AttributeValue` | `.Children(n) -> List<long>`, `.TagOf(n) -> string_view`, `.TextOf(n) -> string_view`, `.Attributes(n) -> unsigned long`, `.AttributeName(n, i)`, `.AttributeValue(n, i)` | a page read back (#1785): a node's children in order, an element's tag (`""` for text), a text node's text (`""` for an element), and an element's attributes in the order they were set; what `hydrate.Build` uses to make the same elements in the browser |
| `GoodTag`, `GoodAttrName`, `GoodField`, `IsVoid`, `IsRawText`, `SafeUrl`, `AttrAllowed` | | the checks `Page` makes, for code that writes HTML itself; `AttrAllowed(tag, name, value)` is `Set`'s whole attribute rule (a good name, not `on...`, a safe URL), which `Patch` also keeps to in the browser |

```okayscript run
import okay.html

html.Page p = html.Page()
long body = p.Add(p.Root(), "body")
long h = p.Add(body, "h1")
p.Text(h, "Tom & <Jerry>")
long a = p.Add(body, "a")
print(p.Set(a, "href", "/notes?id=1&sort=new"))
print(p.Set(a, "href", " JavaScript:alert(1)"))
print(p.Set(a, "onclick", "steal()"))
p.Text(a, "open")
print(p.Render())
print(p.refused)
```

```output
true
false
false
<!DOCTYPE html><html><body><h1>Tom &amp; &lt;Jerry&gt;</h1><a href="/notes?id=1&amp;sort=new">open</a></body></html>
2
```

## okay.net.dns

File: `okayscript/okay/net/dns.okay`; `import okay.net.dns as dns`. The parts of name lookup that need no network,
public so they can be tested against hand-made packets (`okay.net` uses them). Written from RFC 1035 (message format,
compression), RFC 3596 (AAAA), RFC 4343 (case), and the man pages hosts(5) and resolv.conf(5).

| Name | Signature | What it does |
|---|---|---|
| `kTypeA`, `kTypeAaaa`, `kTypeCname` | `const unsigned short` | 1, 28, 5 |
| `EncodeQuery` | `function EncodeQuery(ref string out, unsigned short id, string_view name, unsigned short type) -> bool` | a query with recursion desired; `false` for a name that cannot be written (an empty label, a label over 63 bytes, over 255 in all) |
| `AppendName` | `function AppendName(ref string out, string_view name) -> bool` | a name as labels |
| `DecodeReply` | `function DecodeReply(string_view packet, ref Reply r) -> bool` | header, first question, answer records; `false` for a broken or cut-short message, or a pointer that does not point back |
| `ReadName` | `function ReadName(string_view p, ref unsigned long at, ref string out) -> bool` | a name with compression pointers |
| `Reply`, `Record` | structs | `id`, `flags`, `truncated`, `rcode` (3: no such name), `question`, `questionType`, `answers`; a record's `name`, `type`, `klass`, `ttl`, `data` (a CNAME's data is its target as text) |
| `AddressesFor` | `function AddressesFor(Reply r, string_view name, unsigned short type, ref List<string> out) -> unsigned long` | the raw addresses (4 or 16 bytes) for `name`, following CNAMEs |
| `SameName` | `function SameName(string_view a, string_view b) -> bool` | names equal without ASCII case, a final `.` ignored |
| `HostsLookup` | `function HostsLookup(string_view text, string_view name, ref List<string> out) -> unsigned long` | the addresses a hosts file gives a name or alias |
| `ReadResolvConf` | `function ReadResolvConf(string_view text, ref List<string> servers, ref List<string> search)` | `nameserver` lines (at most 3) and the last `search`/`domain` line |

## okay.web

File: `okayscript/okay/web.okay`; `import okay.web`. **Experimental** (2026-12-12, branch `claude/okayscript-wasm`,
**not merged yet**): only for `--target wasm32` (importing it for another target is OS2265); tested in headless
Chromium (`okayscript/native/tests/wasm/web/`, and the to-do application `examples/okayscript_web/todo/`), not yet in
Firefox, Safari or on a phone. The web page the program runs
in: its elements (the DOM), events, timers, a call every frame, the page's storage and the browser's console. The
JavaScript loader `okayscript build --target wasm32` writes does the work; text crosses as UTF-8. Not in the script VM.

A handler (`On`, `After`, `EachFrame`) is a `() => void` given away with `own`; it is kept for as long as the page
lives (its captures are never freed). `Run()` at the end of main leaves the program running for its handlers: main's
end-of-program cleanup and a debug build's leak report do not run. Without `Run()` the program ends when main returns
and later events do nothing. A panic in a handler ends the program (the page's `onExit` hears its exit code).

```okayscript check target=wasm32
import okay.web as web

web.Element button = web.Make("button")
button.SetText("Say hello")
web.Body().Append(button)
button.On("click", own () => {
    web.Body().SetAttribute("data-said", "hello")
    web.Log("hello")
})
web.Run()
```

| Name | Signature | What it does |
|---|---|---|
| `Element` | `struct Element` with `.Exists()`, `.SetText(text)`, `.Text() -> string`, `.SetAttribute(name, value)`, `.Attribute(name, ref string out) -> bool`, `.RemoveAttribute(name)`, `.SetStyle(property, value)`, `.AddClass(name)`, `.RemoveClass(name)`, `.HasClass(name) -> bool`, `.Value() -> string`, `.SetValue(text)`, `.Append(child)`, `.InsertBefore(child, before)`, `.AppendText(text)`, `.Remove()`, `.Focus()`, `.On(event, own () => void handler)`, `.Release()` | an element of the page; copies are the same element. `Text` is DOM `textContent`; `Value` a form field's value; `SetStyle` with an empty value removes the property; `InsertBefore` puts `child` just before its child `before` (moved, not copied; at the end when `before` does not exist or is not a child) and `AppendText` adds a text node (both #1785); `Release` lets the loader forget it |
| `Element.Handle`, `Take` | `.Handle() -> unsigned int`, `function Take(long n, ref string out) -> bool` | for okay.web's own modules (**Experimental**, branch `claude/okayscript-web-9`, in review): the number the loader knows an element by (`okay.web.canvas` draws an element given to it), and the text or bytes a loader function left ready (its length `n`; false for -1) |
| `NoElement` | `function NoElement() -> Element` | no element (`Exists()` is false): a starting value, and "none" for `InsertBefore` (#1785) |
| `Body` | `function Body() -> Element` | `document.body` |
| `Find` | `function Find(string_view selector) -> Element` | the first element a CSS selector matches; one that does not exist when none does |
| `FindAll` | `function FindAll(string_view selector) -> List<Element>` | every element a CSS selector matches, in page order (`querySelectorAll`); empty when none does |
| `ById` | `function ById(string_view id) -> Element` | the element with this id, or one that does not exist |
| `Make` | `function Make(string_view tag) -> Element` | a new element, off the page until appended |
| `Title`, `SetTitle` | `function Title() -> string`, `function SetTitle(string_view text)` | the page's title |
| `Store`, `Stored`, `Forget` | `function Store(key, value) -> bool`, `function Stored(key, ref string out) -> bool`, `function Forget(key)` | the page's storage (`localStorage`); `Store` is false when the browser refuses, `Stored` false when nothing is kept |
| `Now` | `function Now() -> double` | milliseconds since the page started (`performance.now`) |
| `After` | `function After(double ms, own () => void handler)` | the handler once, after `ms` milliseconds |
| `EachFrame` | `function EachFrame(own () => void handler)` | the handler before every frame the browser draws |
| `EventTarget`, `EventKey`, `PreventDefault` | `function EventTarget() -> Element`, `function EventKey() -> string`, `function PreventDefault()` | inside a handler of `On`: the element the event happened on (one handler on a list hears clicks on its items), a keyboard event's key (`"Enter"`; `""` otherwise), and stopping the browser's own action; outside a handler: no element, `""`, nothing |
| `Log` | `function Log(string_view text)` | a line on the browser's console |
| `Path` | `function Path() -> string` | the page's path (`location.pathname`, percent-encoded as the address bar has it) |
| `Go` | `function Go(string_view path)` | a move inside the page: a new session-history entry with that address (`history.pushState`; no page load, Back comes back), then the `OnNavigate` handlers. An address of another origin is not pushed |
| `OnNavigate` | `function OnNavigate(own () => void handler)` | the handler runs each time the address changes without a page load: `Go`, Back and Forward (`popstate`), and a click on a link marked `data-okay-link` to the same origin, which is pushed instead of loaded (a click with Ctrl, Shift, Alt or Meta, another mouse button, a `target` other than `_self` or a `download` link is left to the browser). Used by `okay.web.route` |
| `Run` | `function Run()` | ends main here and leaves the program running for its handlers |

### okay.web.hydrate

File: `okayscript/okay/web/hydrate.okay`; `import okay.web.hydrate as hydrate`. **Experimental** (2026-12-12, branch
`local/okayscript-web-6`): the browser's half of hydration (stage W12 of `docs/design/okayscript_web.md`), for
`--target wasm32` only. A page made on the server with `okay.html` marks each component's root (`Page.Mark`) and puts
its state in a JSON block (`Page.State`); the program reads the state, finds each root and attaches its handlers to the
elements already there, so nothing is drawn again. Tested in headless Chromium (`okayscript/native/tests/wasm/hydrate/`:
the page made by a native OkayScript program, hydrated by the same component module built for wasm32; the test checks
that no element was added, removed or replaced and that clicks count on from the server's numbers).

Reactive state (2026-12-12, merged, #1782): the server marks the elements that
show a field of a component's state (`Page.Bind` for the text, `Page.BindAttribute` for one attribute); in the browser
`Patch` compares the old and new state field by field (okay.meta) and sets only the elements bound to fields that
changed, and `Live<T>` keeps a component's state and patches on every `Set`. Nothing is drawn again: the hydration test
records every change to the page with a MutationObserver while buttons are clicked, and only the bound button text and
its bound attribute change; every other node stays the same object.

```okayscript check target=wasm32
import okay.json
import okay.web as web
import okay.web.hydrate as hydrate

struct Counter : json.Fields, Copying {
    public string key
    public long count
}

Counter start = hydrate.State<Counter>("okay-state") catch Counter { key = string("a"), count = 0 }
hydrate.Live<Counter> live = hydrate.Live<Counter>("counter", start.key.AsStr(), start.Copy())
web.Element button = web.Find(hydrate.Inside("counter", start.key.AsStr(), "button").AsStr())
button.On("click", own () => {
    Counter next = live.Now()
    next.count = next.count + 1
    live.Set(next)
})
web.Run()
```

| Name | Signature | What it does |
|---|---|---|
| `State` | `function State<T>(string_view id) -> T throws json.ReadError` | the state block `id` read into a `T` (okay.json); a missing block is a ReadError |
| `Root` | `function Root(string_view component, string_view key) -> web.Element` | the root marked `data-okay-component`/`data-okay-key` (`Exists()` is false when there is none) |
| `Selector`, `Inside` | `function Selector(component, key) -> string`, `function Inside(component, key, inner) -> string` | the root's attribute selector (`"` and `\` escaped as CSS strings need), and a descendant selector inside it, for `web.Find` |
| `Done` | `function Done(web.Element root)` | the root marked `data-okay-hydrated="yes"` |
| `Patch` | `function Patch<T>(string_view component, string_view key, T old, T now) -> unsigned long` | for each field of `T` whose value differs, the elements bound to it set (inside that component's root, and since #1785 the root itself): a `Page.Bind` element's text, a `Page.BindAttribute` element's attribute (by `html.AttrAllowed`: no `on...` attribute, no `javascript:` URL). Fields of type `string`, `bool` and numbers are compared and shown as `$"{value}"` shows them (`true`/`false`); others (lists, structs, enums) are passed over. Gives how many elements were set |
| `Live` | `class Live<T>`, `Live<T>(component, key, own T start)`, `.Now() -> T`, `.Set(own T now) -> unsigned long` | a component's state kept in the browser: `Now` a copy (T must have `Copy`, as a struct listing `Copying` has), `Set` patches the page and keeps the new state. A class, so every handler that captures it shares one state |
| `Build` | `function Build(html.Page page, long node) -> web.Element` | the elements of `node` of `page` and everything under it made in the browser (off the page until appended): the same tags, attributes in the same order and text as the server writes for that node, so one `okay.html` render function draws a piece on both sides. Text becomes text nodes, never markup |
| `Keyed` | `class Keyed<T>`, `Keyed<T>(listName, componentName, own (T) => string key, own (T) => html.Page render, List<T> start)`, `.Set(List<T> now) -> ListChanges`, `.Now() -> List<T>`, `.Length()`, `.Exists()` | a keyed list (see above): the constructor takes over the items the server drew for `start` (one not drawn is made, a marked child not in `start` is taken out); `Set` brings the page to `now`. `render` gives a page whose root's first child is the item's root. A key that comes twice is kept the first time. T must have `Copy` |
| `ListChanges` | `struct ListChanges { added, removed, moved, set }` | what one `Set` changed: items made, taken out, moved, and bound elements patched |

Keyed lists (2026-12-12, merged #1785, **Experimental**): the server marks a list's
container with `Page.KeyedList` and each item's root with `Page.Mark` (the item's key); in the browser `Keyed<T>` takes
the drawn items over and `Set(now)` brings the page to a new list with the fewest changes. Items whose keys are gone are
taken out, new ones are made with the component's own `okay.html` render function (`Build`), and of the items that stay
only those out of order are moved (all but one longest run of items already in order, found by patience sorting), so
every other item stays the same element with its focus, form values and handlers. Items that stay get `Patch` for the
fields that changed. `Patch` now also sets the bindings on a component's root itself. Tested in headless Chromium
(`okayscript/native/tests/wasm/keyed/`: a MutationObserver sees only the items whose keys came, went or moved; moves,
additions, removals, a reversal, a repeated key, an emptied list) and by the Notes front end
(`okayscript/native/tests/wasm/notes/`).

```okayscript check target=wasm32
import okay.html
import okay.json
import okay.web as web
import okay.web.hydrate as hydrate

struct Item : json.Fields, Copying {
    public string key
    public string label
}

function Draw(Item it) -> html.Page {
    html.Page p = html.Page()
    long li = p.AddText(p.Root(), "li", it.label.AsStr())
    p.Mark(li, "item", it.key.AsStr())
    return p
}

List<Item> start = List<Item>()
start.Push(Item { key = string("a"), label = string("Apples") })
hydrate.Keyed<Item> list = hydrate.Keyed<Item>("shelf", "item", own (Item it) => string(it.key.AsStr()),
                                               own (Item it) => Draw(it), start)
web.ById("add").On("click", own () => {
    List<Item> next = list.Now()
    next.Push(Item { key = $"{next.Length()}", label = string("More") })
    hydrate.ListChanges c = list.Set(next)
    web.Log($"added {c.added}")
})
web.Run()
```

### okay.web.fetch

File: `okayscript/okay/web/fetch.okay`; `import okay.web.fetch as fetch`. **Experimental** (2026-12-12,
merged #1785; stage W10's fetch): okay.http's client in the browser, for `--target wasm32`
only. `Send` sends an `http.Request` with the browser's `fetch()` and gives the answer as an `http.Response`, the same
types a server and `http.Send` use. The page cannot wait, so the answer comes to a handler. `q.target` is the address: a
path of the page's site, anything relative to the page, or a whole URL (another site answers only when its CORS rules
allow). The browser adds Host, Content-Length and cookies itself and leaves out the header fields the Fetch standard
forbids. Status 0 means no answer came (a network failure, a bad address, a refusal); `reason` is then the browser's
message. A redirect is followed. Tested through the Notes front end in headless Chromium (`tests/wasm/notes`: GET, POST,
PUT and DELETE with JSON bodies and a Bearer header, answers 200, 201, 204, 401 and 422); response header fields and
status 0 are not checked by a test yet.

```okayscript check target=wasm32
import okay.http
import okay.web as web
import okay.web.fetch as fetch

http.Request q = http.NewRequest("POST", "/api/notes")
q.headers.Add("Content-Type", "application/json")
q.body = string("{\"title\":\"milk\"}")
fetch.Send(q, own (http.Response r) => {
    web.Log($"{r.status} {r.body.AsStr()}")
})
web.Run()
```

| Name | Signature | What it does |
|---|---|---|
| `Send` | `function Send(http.Request q, own (http.Response) => void done)` | `q` sent with `fetch()` (its method, header fields and body; `target` as the address); `done` runs with the answer: status, reason, header fields and body (status 0: no answer) |

### okay.web.websocket

File: `okayscript/okay/web/websocket.okay`; `import okay.web.websocket as socket`. **Experimental** (2026-12-12, branch
`claude/okayscript-web-9`, in review; stage W10's WebSocket client): `okay.http.websocket.client` in the browser, for
`--target wasm32` only, with the browser's own `WebSocket`. The same `websocket.Message` values (Text, Binary, and a
Close with its code and reason) and `websocket.WsError` errors as the native client, and the same calls where a page
can make them: `Dial`, `SendText`, `SendBinary`, `Close`, `IsOpen`. A page cannot wait, so there is no `Read`: each
message comes to the `OnMessage` handlers as it arrives, and the last one is the Close (the server's code and reason,
1005 when it gave none, 1006 when the connection failed or ended without one). No `Ping` (a browser answers pings
itself and sends none) and no timeouts. The address may be `ws://`, `wss://`, `http(s)://` (read as ws and wss) or
relative to the page (`/chat`). Tested in headless Chromium against an echo server on the page's origin
(`okayscript/native/tests/wasm/socket/`: an address refused, a send before the open, Text and Binary both ways with
bytes 0 and 255 and UTF-8, a close code a page may not send, the server's Close, a connection that fails); not against
a real OkayScript server in the browser yet, and not in Firefox, Safari or on a phone.

```okayscript check target=wasm32
import okay.http.websocket as websocket
import okay.web as web
import okay.web.websocket as socket

try {
    socket.Client s = try socket.Dial("/chat")
    s.OnOpen(own () => {
        try {
            try s.SendText("hello")
        } catch (websocket.WsError e) {
            web.Log(websocket.ErrorText(e).AsStr())
        }
    })
    s.OnMessage(own (websocket.Message m) => {
        if (m.kind == websocket.Kind.Close) {
            web.Log($"closed {m.code}")
        } else {
            web.Log(m.data.AsStr())
        }
    })
} catch (websocket.WsError e) {
    web.Log(websocket.ErrorText(e).AsStr())
}
web.Run()
```

| Name | Signature | What it does |
|---|---|---|
| `Dial` | `function Dial(string_view url, string_view protocol = "") -> Client throws websocket.WsError` | starts connecting at once (asking for `protocol` when it is not `""`); `BadHandshake` when the browser refuses the address (not ws, wss, http or https, or with a fragment) |
| `Client` | `struct Client` with `.IsOpen()`, `.IsConnecting()`, `.Protocol() -> string`, `.Buffered() -> unsigned long`, `.OnOpen(own () => void)`, `.OnMessage(own (websocket.Message) => void)`, `.SendText(s)`, `.SendBinary(bytes)`, `.Close(code = 1000, reason = "")` | a socket of the page (copies are the same socket). The sends give `Closed` when it is not open; `Close` gives `Protocol` for a code other than 1000 or 3000 to 4999 or a reason over 123 bytes |

### okay.web.indexeddb

File: `okayscript/okay/web/indexeddb.okay`; `import okay.web.indexeddb as indexeddb`. **Experimental** (2026-12-12,
branch `claude/okayscript-web-9`, in review; stage W10's storage): the browser's IndexedDB as a simple key/value store,
for `--target wasm32` only. `okay.web`'s `Store` keeps a little text in `localStorage` and answers at once; this keeps
any number of values of any size (bytes) and answers later: each call gives control back at once and its `done`
handler runs with an `Answer`. A `Store` is a database's name and one object store in it; the first call opens the
database (and makes the object store when it is not there: the database's version goes up by one). Calls on one store
run in the order they were made. Tested in headless Chromium (`okayscript/native/tests/wasm/storage/`: text and bytes
with 0 and 255, a missing key, the keys in order, a removal, a second store in the same database, a clear, and the
values found again by a second visit); not yet in Firefox, Safari or on a phone.

```okayscript check target=wasm32
import okay.web as web
import okay.web.indexeddb as indexeddb

indexeddb.Store drafts = indexeddb.Open("notes", "drafts")
drafts.Put("7", "milk", own (indexeddb.Answer a) => {
    if (!a.ok) {
        web.Log(a.error.AsStr())
    }
})
drafts.Get("7", own (indexeddb.Answer a) => {
    if (a.found) {
        web.Log(a.value.AsStr())
    }
})
web.Run()
```

| Name | Signature | What it does |
|---|---|---|
| `Open` | `function Open(string_view database, string_view store) -> Store` | names a store (no work until a call) |
| `Store` | `.Put(key, value, done)`, `.Get(key, done)`, `.Remove(key, done)`, `.Keys(done)`, `.Clear(done)`; `done` is `own (Answer) => void` | keep a value under a key (replacing), read it, remove it (ok when it was not there), list the keys, empty the store |
| `Answer` | `struct Answer { bool ok; bool found; string value; List<string> keys; string error }` | `ok`: it worked (else `error` is the browser's reason); `found` and `value` for `Get`; `keys` for `Keys`, in IndexedDB's order (text by UTF-16 code units). A value another program kept that is not text or bytes is an error |

### okay.web.canvas

File: `okayscript/okay/web/canvas.okay`; `import okay.web.canvas as canvas`. **Experimental** (2026-12-12, branch
`claude/okayscript-web-9`, in review; stage W10's canvas 2D): drawing on a `<canvas>` element with its 2D context, for
`--target wasm32` only: rectangles, paths, text, images and pixels. Coordinates are the canvas's own pixel grid (its
`width` and `height`), x to the right and y down; angles in radians; colours and fonts are CSS text (a text the canvas
does not understand is ignored). The drawing state stays until changed; `Save` and `Restore` keep and bring it back.
Not here: gradients, patterns, clipping, shadows, compositing modes, dashes, WebGL and WebGPU. Tested in headless
Chromium (`okayscript/native/tests/wasm/canvas/`: each operation's pixels read back with `Pixels` and with
`getImageData` itself; antialiased edges and text only as "something was drawn"); not yet in Firefox, Safari or on a
phone.

```okayscript check target=wasm32
import okay.web as web
import okay.web.canvas as canvas

canvas.Canvas c = canvas.Of(web.ById("picture"))
c.SetFill("#3366cc")
c.FillRect(10, 10, 100, 50)
c.SetStroke("black")
c.BeginPath()
c.Arc(80, 80, 30, 0, 6.283185307179586)
c.Stroke()
c.SetFont("16px sans-serif")
c.FillText("Hello", 10, 120)
string rgba = c.Pixels(0, 0, 4, 4)
web.Log($"{rgba.Length()} bytes")
```

| Name | Signature | What it does |
|---|---|---|
| `Of` | `function Of(web.Element element) -> Canvas` | the element's 2D context (`getContext("2d")`); one that does not exist (`Exists()` false) for an element that is not a `<canvas>` |
| size and state | `.Width()`, `.Height()`, `.SetSize(w, h)`, `.SetFill(css)`, `.SetStroke(css)`, `.SetLineWidth(w)`, `.SetFont(css)`, `.SetTextAlign(a)`, `.SetTextBaseline(b)`, `.SetAlpha(a)`, `.Save()`, `.Restore()`, `.Translate(x, y)`, `.Rotate(angle)`, `.Scale(x, y)`, `.ResetTransform()` | the grid (setting it clears the canvas) and the drawing state |
| rectangles | `.FillRect(x, y, w, h)`, `.StrokeRect(x, y, w, h)`, `.ClearRect(x, y, w, h)` | filled, outlined, made transparent |
| paths | `.BeginPath()`, `.MoveTo(x, y)`, `.LineTo(x, y)`, `.CurveTo(cx, cy, x, y)`, `.BezierTo(c1x, c1y, c2x, c2y, x, y)`, `.Arc(x, y, r, start, end, backwards = false)`, `.Rect(x, y, w, h)`, `.ClosePath()`, `.Fill()`, `.Stroke()` | a path, then filled (nonzero rule) or drawn along |
| text | `.FillText(text, x, y)`, `.StrokeText(text, x, y)`, `.Measure(text) -> double` | text in the current font; `Measure` its width in pixels |
| images | `.DrawImage(image, x, y) -> bool`, `.DrawImageScaled(image, x, y, w, h) -> bool` | an `<img>` (once loaded), another canvas or a `<video>`; false when it is none of those or not ready |
| pixels | `.Pixels(x, y, w, h) -> string`, `.PutPixels(rgba, x, y, w, h) -> bool` | the pixels as bytes (red, green, blue, alpha for each, row by row; `""` when refused), and bytes of that form put as they are (false when not `w * h * 4` bytes) |

### okay.web.route

File: `okayscript/okay/web/route.okay`; `import okay.web.route as route`. **Experimental** (2026-12-12, branch
merged #1782): client-side routing (stage W12), for `--target wasm32` only. The page's
path chooses the view, and moving between views changes the address without loading a page, so Back, Forward,
bookmarks and shared links keep working. Patterns follow `okay.http.router`'s rules exactly (both use
`okay.http.pattern`): words matched as written, `:name` for one segment, a last `*name` for the rest; the path is cut
into percent-decoded segments by `form.Segments`, and a path it refuses goes to `NotFound`. A link written
`<a href="/notes/7" data-okay-link>` moves the same way when clicked (`web.OnNavigate`). The server should answer every
path the routes take with the same page, so a reload opens the right view. Tested in headless Chromium
(`okayscript/native/tests/wasm/route/`: links, `Go`, Back and Forward, a percent-encoded path, a path no route takes;
a marker on `window` must survive every move); not yet in Firefox, Safari or on a phone.

```okayscript check target=wasm32
import okay.web as web
import okay.web.route as route

route.Routes r = route.Routes()
r.Add("/", own (route.Params p) => { web.ById("view").SetText("home") })
r.Add("/notes/:id", own (route.Params p) => {
    string_view id = p.Get("id") ?? ""
    web.ById("view").SetText(id)
})
r.NotFound(own () => { web.ById("view").SetText("not found") })
route.Start(r)
web.ById("next").On("click", own () => { route.Go("/notes/8") })
web.Run()
```

| Name | Signature | What it does |
|---|---|---|
| `Routes` | `struct Routes`, `Routes()`, `.Add(path, own (Params) => void show) -> bool`, `.NotFound(own () => void show)`, `.Show(path) -> bool` | the routes: `Add` is false for a pattern `okay.http.pattern` refuses; `Show` runs the first matching route for a path (as `location.pathname` has it), or `NotFound`'s handler, and is true when a route matched |
| `Params` | `type Params = pattern.Params` (`.Get(name) -> string_view?`, `.Count()`) | the named parts of the path; the same type as `router.Params` |
| `Start` | `function Start(own Routes routes)` | the routes become the page's: the view for the page's path now, and again on every move (`Go`, Back and Forward, a `data-okay-link` click). A second `Start` replaces the routes |
| `Go` | `function Go(string_view path)` | a new history entry with that address, then its view (`web.Go`) |

## okay.os.cmdline

File: `okayscript/okay/os/cmdline.okay`; `import okay.os.cmdline`. The command line: how a Windows command line is split
into arguments and how arguments are quoted, and (design note 172) `CommandLine`, the option parser. Pure text
functions, so they work (and are tested) on all three targets; `okay.os` uses the first part on Windows.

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

**Options** (design note 172, **Implemented** on all three targets; tracker row L-6). `CommandLine` reads `--flag`,
`--key=value`, `--key value`, `-k`, `-k value`, `-kvalue`, grouped short flags `-abc`, positionals, `--` (everything
after it a positional) and a lone `-` (a positional). It is the engine's parser (`okay::CommandLine`), moved here from
the engine port `engine.core.command_line`, which keeps its old names on top of it; numbers are read as C's `strtoll`
and `strtod` read them (also hexadecimal floats and `inf`), the whole text, out of range refused.

| Name | Signature | What it does |
|---|---|---|
| `CommandLine` | `public struct CommandLine`, `CommandLine()` | the declared options, then what one `Parse` found |
| `Flag`, `Value`, `OptionalValue` | `function Value(ref this, string_view name, string_view valueName, string_view help = "", string_view def = "")` | declare `--name` with no value, with a value (and a default), or with a value that may be left out (the next argument is taken unless it starts with `-`) |
| `Short` | `function Short(ref this, unsigned char letter)` | a one-letter name (`-w`) for the option declared last |
| `AllowUnknown` | `function AllowUnknown(ref this, bool allow = true)` | unknown `--options` are kept (`--k=v` as k=v, `--k` as a flag) instead of being an error |
| `Parse` | `function Parse(ref this, List<string> args) -> bool` | read the arguments (without the program name); false on a bad command line, and `Error()` says why (`unknown option --x`, `--width needs a value (N)`, `--verbose does not take a value`) |
| `Has`, `Get`, `GetAll` | `function Get(this, string_view name, string_view def = "") -> string` | given at all; the last value given, else the declared default, else `def`; every value of a repeated option |
| `GetInt`, `GetLong`, `GetFloat`, `GetDouble`, `GetBool` | `function GetLong(this, string_view name, long def = 0) -> long` | the value as a number (`def` when it is not one, or out of the type's range), or as a truth value (a flag is true; `0`, `false`, `off`, `no` in any case are false). `GetLong` and `GetDouble` are new (design note 172) |
| `TryGetInt`, `TryGetFloat` | `function TryGetInt(ref this, string_view name, int lo, int hi, ref int out) -> bool` | with a range: false, with `Error()` set, when the value is given but bad or outside [lo, hi] |
| `Positionals`, `Error` | `function Positionals(this) -> List<string>` | the arguments that are not options; why `Parse` failed |
| `Usage` | `function Usage(this, string_view program, string_view summary = "") -> string` | `Usage: program [options]`, the summary and an aligned table of the options with their help and defaults |
| `ParseIntStrict`, `ParseFloatStrict` | `function ParseIntStrict(string_view s, ref long v) -> bool` | the number readers it uses: the whole text as `strtoll` (base 10) or `strtod` reads it, refusing NaN and values out of range |
| `FLAG`, `VALUE`, `OPTIONAL_VALUE` | `public const int` | the option kinds |

```okayscript run
import okay.os.cmdline as cmdline

var c = cmdline.CommandLine()
c.Flag("verbose", "say more")
c.Short('v')
c.Value("width", "N", "window width", "1280")
List<string> args = List<string>()
foreach (a in ["-v", "--width=800", "level1.scene"]) {
    args.Push(string(a))
}
if (c.Parse(args)) {
    print($"{c.Has("verbose")} {c.GetLong("width")} {c.Positionals().Length()}")
}
var bad = cmdline.CommandLine()
bad.Value("width", "N")
args.Clear()
args.Push(string("--height"))
print($"{bad.Parse(args)}: {bad.Error()}")
print(c.Usage("game").AsStr())
```

```output
true 800 1
false: unknown option --height
Usage: game [options]

Options:
  -v, --verbose  say more
      --width N  window width (default 1280)

```

## okay.window

File: `okayscript/okay/window.okay`; `import okay.window`. Windows for programs, without OkayEngine: a `Display` (one
connection to the system's window server) makes `Window`s, gives their `Event`s, shows a `Canvas` of pixels and text in
a window, and reads and writes the clipboard. **Incomplete**: on branches `local/okayscript-domains` and
`local/okayscript-desktop`, **not merged yet**.
Works on Linux with an X11 server that listens on TCP, tested against a private Xvfb display
(`okayscript/native/tests/window/run_window.sh`, 12 checks with the controls and the reference text editor); our own
code speaks the X11 protocol (no Xlib or xcb).
**Windows: Experimental, unverified.** The same API over user32, gdi32 and comdlg32, which a program loads while it runs
(okay.os.layer's loader, as okay.dylib does) and calls through C function pointers. A program cannot give Windows a
function of its own to call, so the windows use user32's `DefWindowProcW` and the Display reads each message before it is
dispatched: keys, the mouse and `WM_PAINT` become events; the close button, Alt+F4 and `RequestClose` give `Close` events
and leave the window open; sizes and the focus are read after each message. `Show` draws into a DIB section with a
fixed-pitch font (Consolas, or another fixed-pitch font) and copies it in at once; `ChooseFile` shows the system's Open
and Save As dialogs. It is built for windows-x64 and its start runs through the kernel32 stand-ins, which have no
user32 (`tests/run/window_windows.okay` stops there with that error); everything after that has **not run on Windows
yet** (the same test's `window_windows.real.out` is for the real Windows run of `okaycodegen-run`). A window closed
while `DefWindowProcW` runs (from the taskbar) is gone at once; its `Close` event comes after.
**Not yet:** a local X server reached only through its Unix domain socket (`:0` on most desktops; okay.net has no Unix
sockets yet, another branch adds them; the place is marked SEAM in `Connect`), Wayland, macOS (parked), screens whose
pixels are not 32 bits, and characters above U+FFFF (shown as `?`). Not in the script VM.
**Text on X11** is drawn by the server with a fixed-width font: the one `$OKAY_WINDOW_FONT` names (an X logical font
description) when it is set and the server has it, else the misc-fixed 6x13 font with Unicode glyphs
(`-misc-fixed-medium-r-semicondensed--13-120-75-75-c-60-iso10646-1`, on most desktops), else `fixed` (Latin-1, in
every X server; other characters show as `?`). With a Unicode font, text is sent as 16-bit characters, so a character
the font has is drawn with its glyph (`tests/window/unicode.okay`, with the server's Type1 Courier 10 Pitch).

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Open` | `function Open() -> Display throws WindowError` | connects to the display named by `$DISPLAY` (Windows: loads user32, gdi32 and comdlg32) | `NoDisplay`, `Refused`, `Lost`, `Protocol`, `Unsupported` |
| `OpenNamed` | `function OpenNamed(string_view name) -> Display throws WindowError` | connects to `host:N` (TCP port 6000 + N) or `:N` (tried at 127.0.0.1); sends the MIT-MAGIC-COOKIE-1 of `$XAUTHORITY` or `~/.Xauthority` when it has one | as `Open` |
| `Display.NewWindow` | `function NewWindow(ref this, string_view title, int width, int height) -> Window throws WindowError` | a top-level window, shown at once; its close button gives a `Close` event | |
| `Display.SetTitle` | `function SetTitle(ref this, Window w, string_view title) throws WindowError` | the title (UTF-8) | |
| `Display.Place` | `function Place(ref this, ref Window w, int x, int y, int width, int height) throws WindowError` | moves and sizes it (a window manager may change both; a `Resize` event says the size it got) | |
| `Display.CloseWindow` | `function CloseWindow(ref this, Window w) throws WindowError` | removes the window | |
| `Display.Show` | `function Show(ref this, Window w, Canvas c) throws WindowError` | the canvas in the window with its text: both are drawn into a pixmap of the window first and copied in at once, so the window never shows pixels without their text | |
| `Display.Capture`, `CaptureScreen` | `function Capture(ref this, Window w) -> Canvas throws WindowError`, `function CaptureScreen(ref this) -> Canvas throws WindowError` | what the window (or the whole screen) shows now, read back (for tests and screenshots) | |
| `Display.HasSystemFileDialog`, `ChooseFile` | `function ChooseFile(ref this, Window w, bool save, string_view title, string_view folder, string_view name, ref string path) -> bool throws WindowError` | the system's own Open or Save As dialog, where it has one (Windows: `GetOpenFileNameW`, `GetSaveFileNameW`); X11 has none (`Unsupported`): `okay.window.controls.FileDialog` draws one | `Unsupported` |
| `Display.Wait` | `function Wait(ref this, ref Event e, long ms) -> bool throws WindowError` | the next event, or false after `ms` milliseconds (below 0: wait for one); answers other programs' clipboard requests meanwhile | `Lost` |
| `Display.Sync` | `function Sync(ref this) throws WindowError` | waits until the server has done every request so far | |
| `Display.SetClipboard` | `function SetClipboard(ref this, Window w, string_view text) throws WindowError` | offers `text` as the clipboard (UTF-8 and Latin-1) | |
| `Display.Clipboard` | `function Clipboard(ref this, Window w, long ms) -> string throws WindowError` | the clipboard's text, from any program (this one too), or `""` | |
| `Display.TextWidth` | `function TextWidth(this, string_view text) -> int` | the width of text in the server's font; `charWidth`, `fontAscent`, `fontDescent`, `screenWidth`, `screenHeight` are fields | |
| `Display.SimulateKey`, `SimulateMove`, `SimulateButton`, `RequestClose` | | input as if a person typed, moved the mouse, clicked or pressed a window's close button (the server's XTEST extension), for tests and automation | `Unsupported` without XTEST |
| `Display.Close` | `function Close(ref this)` | ends the connection; the server removes its windows | |
| `Canvas` | `Canvas(int width, int height)` | pixels `0xRRGGBB`, all 0 at first; `width`, `height` | |
| `Canvas.Fill`, `FillRect`, `Frame`, `SetPixel`, `Pixel` | `function FillRect(ref this, int x, int y, int w, int h, unsigned int color)` and so on | draw; everything outside the canvas and its clip rectangle is left out | |
| `Canvas.Clip`, `NoClip`, `ClipArea` | `function Clip(ref this, int x, int y, int w, int h)` | drawing (pixels and text) only inside a rectangle from now on; the whole canvas again; the rectangle now | |
| `Canvas.Cover` | `function Cover(ref this, int x, int y, int w, int h)` | text drawn before it does not show inside the rectangle: for something laid over what is drawn (an open menu) | |
| `Canvas.Text` | `function Text(ref this, int x, int y, string_view text, unsigned int color)` | text whose baseline starts at (x, y), drawn by the server when shown | |
| `Event` | `kind`, `window`, `x`, `y`, `width`, `height`, `button`, `key`, `text`, `mods`, `time` | `EventKind`: `None`, `Redraw`, `KeyDown`, `KeyUp`, `MouseDown`, `MouseUp`, `MouseMove`, `Resize`, `Close`, `FocusIn`, `FocusOut`; `key` is the key's keysym (`'a'`, `KEY_ENTER`, `KEY_LEFT`, `KEY_PAGE_UP`, `KEY_F1` + n ...), `text` what it types; `mods` has `MOD_SHIFT`, `MOD_CONTROL`, `MOD_ALT`; `time` is when (milliseconds of the window server's clock, for double clicks); button 4 and 5 are the wheel | |
| `WindowError`, `ErrorText` | `NoDisplay(string why)`, `Refused(string why)`, `Lost`, `Protocol(string what)`, `Unsupported(string what)` | why, and the error in words | |

A canvas needs no display (the window parts need a running X server, so this page only compiles them):

```okayscript run
import okay.window

window.Canvas c = window.Canvas(6, 3)
c.Fill(0x000000)
c.FillRect(1, 1, 3, 5, 0xff0000)
print(c.Pixel(2, 2) == 0xff0000)
print(c.Pixel(0, 0))
```

```output
true
0
```

A window that shows a greeting until it is closed:

```okayscript check
import okay.window

try {
    window.Display d = try window.Open()
    window.Window w = try d.NewWindow("Hello", 320, 120)
    window.Canvas c = window.Canvas(320, 120)
    c.Fill(0x202830)
    c.Text(20, 60, "Hello from OkayScript", 0xffffff)
    window.Event e = window.Event()
    bool open = true
    while (open) {
        try d.Show(w, c)
        if (try d.Wait(ref e, -1)) {
            open = e.kind != window.EventKind.Close
        }
    }
    d.Close()
} catch (window.WindowError e) {
    print(window.ErrorText(e))
}
```

## okay.window.controls

File: `okayscript/okay/window/controls.okay`; `import okay.window.controls`. The controls of a window, drawn into a
`Form`'s canvas in immediate mode: each frame the program calls the controls in order, and each call draws itself and
says what happened to it. What a control must remember between frames (a text area's text, a list's selection, a scroll
position, a file dialog) is a value the program keeps and passes with `ref`. **Incomplete**: on branches
`local/okayscript-domains` and `local/okayscript-desktop`, **not merged yet**; tested on Linux against Xvfb with
simulated clicks, the wheel and keys (`tests/window/controls.okay`, `tests/window/widgets.okay`), and in a whole
program, the reference text editor `examples/okayscript_desktop/text_editor`, driven from outside
(`tests/window/editor_driver.okay`). `TextEdit` is also tested without a display on every target
(`tests/run/window_textedit.okay`). **Not yet:** a caret or selection in the one-line `TextField` (it adds and removes
at its end), keyboard focus moved with Tab, menus opened from the keyboard (Alt), a horizontal scroll bar (a long line
scrolls with the caret), right-to-left text, wide characters (each character is one cell wide; see okay.window for
which characters show).
Layout: one control per line, or side by side between `Row` and `EndRow`; a width of 0 reaches the right edge and a
`TextArea`, `ListBox` or scroll area height of 0 reaches the bottom (above the status line), so they follow the window's
size. A control is known by its label (a text field, text area, list or scroll area by its name).

| Name | Signature | What it does |
|---|---|---|
| `Form` | `Form(window.Display d)` | a form for the display's font; `canvas` is what to show |
| `Feed` | `function Feed(ref this, window.Event e)` | give it each event of its window (mouse, wheel and keys) |
| `SyncClipboard` | `function SyncClipboard(ref this, ref window.Display d, window.Window w) throws window.WindowError` | after `Feed`, before `Begin`: offers what a text area copied or cut, and fetches the clipboard when Ctrl+V was pressed |
| `Begin`, `End` | `function Begin(ref this, int width, int height)`, `function End(ref this)` | start a frame (the canvas cleared at that size), end it (open menus drawn on top; the input of the frame used up) |
| `Label` | `function Label(ref this, string_view text)` | text on one line |
| `Button` | `function Button(ref this, string_view label) -> bool` | true on the frame it was clicked (pressed and released on it) |
| `Check` | `function Check(ref this, string_view label, ref bool on) -> bool` | a check box: a click turns `on` over; true on that frame |
| `TextField` | `function TextField(ref this, string_view name, ref string value, int columns = 0) -> bool` | a one-line field: a click gives it the keys, typing adds at the end, Backspace removes the last character; true on the frame Enter was pressed in it |
| `TextArea` | `function TextArea(ref this, string_view name, ref TextEdit t, int width = 0, int height = 0, bool lineNumbers = false) -> bool` | multi-line text: a click puts the caret, dragging, Shift with a click or an arrow key and a double click (a word) select; arrows, Home, End (with Ctrl: the whole text), Page Up and Down move; Backspace, Delete, Enter (keeping the indentation) and Tab edit; Ctrl+A, C, X, V select all, copy, cut, paste; Ctrl+Z undoes, Ctrl+Y and Ctrl+Shift+Z redo; the wheel and its scroll bar scroll; true on a frame the text changed |
| `ListBox` | `function ListBox(ref this, string_view name, List<string> items, ref ListState s, int width = 0, int rows = 0) -> ListAction` | a list: a click chooses (`Selected`), a double click or Enter opens (`Opened`), Up, Down, Home, End, Page Up and Down choose; the wheel and its scroll bar scroll |
| `BeginScroll`, `EndScroll` | `function BeginScroll(ref this, string_view name, ref ScrollState s, int width = 0, int height = 0)`, `function EndScroll(ref this, ref ScrollState s)` | the controls between them go into an area that scrolls up and down (the wheel, its scroll bar) |
| `MenuBar`, `Menu`, `EndMenuBar` | `function Menu(ref this, string_view label) -> bool` | a menu bar along the top; `Menu` is true while that menu is open (a click on its label opens and closes it) |
| `ContextMenu` | `function ContextMenu(ref this, string_view name) -> bool` | a menu a right click on the control placed last opens at the mouse; true while open |
| `MenuItem`, `MenuSeparator`, `EndMenu` | `function MenuItem(ref this, string_view label, string_view shortcut = "", bool enabled = true) -> bool` | the open menu's items: true on the frame one was chosen (the menu closes); a disabled item is grey and does nothing; a press outside the menu or Escape closes it, and that press goes no further |
| `StatusLine` | `function StatusLine(ref this, string_view text)` | a line of text along the bottom of the window |
| `Shortcut` | `function Shortcut(ref this, unsigned int key, unsigned int modifiers) -> bool` | true once for a key pressed on this frame with exactly these modifiers (`window.MOD_CONTROL` ...); no control sees the key afterwards |
| `SetFocus`, `Focused` | `function SetFocus(ref this, string_view name)`, `function Focused(this) -> string_view` | the control that takes the keys |
| `SetSpacing` | `function SetSpacing(ref this, int pixels)` | the gap between controls and around them (6 at first) |
| `ShowFileDialog` | `function ShowFileDialog(ref this, ref FileDialog dlg) -> DialogResult` | the file dialog laid out in the whole window: its folders and files (folders first), Up, a name field, Open or Save, Cancel; `Waiting`, `Chosen` (`dlg.path`) or `Cancelled` (Cancel or Escape) |
| `TextEdit` | `TextEdit()`; `SetText`, `Text`, `Saved`, `modified`, `LineCount`, `Line`, `LineStart`, `LineEnd`, `LineOf`, `CaretLine`, `CaretColumn`, `caret`, `anchor`, `Select`, `SelectAll`, `SelectWord`, `SelectedText`, `HasSelection`, `Insert`, `DeleteSelection`, `Undo`, `Redo`, `CanUndo`, `CanRedo`, `Find(what, matchCase = true)`, `Press(e, page, clipboard, ref copied)` | the text of a text area: places are byte offsets into its UTF-8 (the caret moves over whole characters); typing joins one undo step; `modified` comes back to false when undo reaches the saved text; `Find` selects the next match after the selection, from the start again when none is after it; a tab reaches the next multiple of `TAB_WIDTH` (4) columns |
| `ListState`, `ListAction` | `selected` (-1 none), `top`; `None`, `Selected`, `Opened` | a list's state, and what it did |
| `ScrollState` | `offset`, `content` | how far a scroll area is scrolled, and how tall its content was |
| `FileDialog`, `DialogMode`, `DialogResult` | `function Start(ref this, ref window.Display d, window.Window w, DialogMode how, string_view startFolder, string_view startName) throws window.WindowError`; `Open`, `Save`; `Waiting`, `Chosen`, `Cancelled` | a file dialog: X11 has none of the system's, so the form draws one from the folder's listing (okay.fs); where the system has one (`Display.HasSystemFileDialog`), `Start` shows it |

A form with a label, a field and a button:

```okayscript check
import okay.window
import okay.window.controls

try {
    window.Display d = try window.Open()
    window.Window w = try d.NewWindow("Greeter", 300, 120)
    controls.Form f = controls.Form(d)
    string name = string("")
    string greeting = string("")
    window.Event e = window.Event()
    bool open = true
    while (open) {
        while (try d.Wait(ref e, 30)) {
            f.Feed(e)
            if (e.kind == window.EventKind.Close) {
                open = false
            } else if (e.kind == window.EventKind.Resize) {
                w.width = e.width
                w.height = e.height
            }
        }
        f.Begin(w.width, w.height)
        f.Label("Your name")
        bool entered = f.TextField("name", ref name)
        if (f.Button("Greet") || entered) {
            greeting = $"Hello, {name}!"
        }
        f.Label(greeting.AsStr())
        f.End()
        try d.Show(w, f.canvas)
    }
    d.Close()
} catch (window.WindowError e) {
    print(window.ErrorText(e))
}
```

A `TextEdit` needs no display: here keys are given to it as a text area gives them.

```okayscript run
import okay.window
import okay.window.controls

controls.TextEdit t = controls.TextEdit()
t.SetText("one\ntwo")
window.Event e = window.Event()
e.kind = window.EventKind.KeyDown
e.key = window.KEY_END
string copied = string("")
t.Press(e, 10, "", ref copied)
e.key = 's' as unsigned int
e.text = string("s")
t.Press(e, 10, "", ref copied)
print($"[{t.Line(0)}] line {t.CaretLine()} column {t.CaretColumn()} modified {t.modified}")
print(t.Find("two"))
print(t.SelectedText())
t.Undo()
print($"[{t.Text()}] modified {t.modified}")
```

```output
[ones] line 0 column 4 modified true
true
two
[one
two] modified false
```

A small editor: a menu bar, a text area that fills the window, a context menu and a status line (the reference text
editor, `examples/okayscript_desktop/text_editor/text_editor.okay`, adds files, find, more windows and the rest):

```okayscript check
import okay.window
import okay.window.controls

try {
    window.Display d = try window.Open()
    window.Window w = try d.NewWindow("Notes", 480, 320)
    controls.Form f = controls.Form(d)
    controls.TextEdit t = controls.TextEdit()
    f.SetFocus("text")
    window.Event e = window.Event()
    bool open = true
    while (open) {
        while (try d.Wait(ref e, 30)) {
            f.Feed(e)
            open = e.kind != window.EventKind.Close
        }
        try f.SyncClipboard(ref d, w)
        f.Begin(w.width, w.height)
        f.MenuBar()
        if (f.Menu("Edit")) {
            if (f.MenuItem("Undo", "Ctrl+Z", t.CanUndo())) {
                t.Undo()
            }
            if (f.MenuItem("Select all", "Ctrl+A")) {
                t.SelectAll()
            }
            f.EndMenu()
        }
        f.EndMenuBar()
        f.TextArea("text", ref t, 0, 0, true)
        if (f.ContextMenu("text menu")) {
            if (f.MenuItem("Select all")) {
                t.SelectAll()
            }
            f.EndMenu()
        }
        f.StatusLine($"Line {t.CaretLine() + 1}, Column {t.CaretColumn() + 1}")
        f.End()
        try d.Show(w, f.canvas)
    }
    d.Close()
} catch (window.WindowError e) {
    print(window.ErrorText(e))
}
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
| `Environment()`, `Env(name, ref out)` | the start code's environment, or the program's own copy after a change | `GetEnvironmentStringsW`, `GetEnvironmentVariableW` |
| `SetEnv(name, value)`, `UnsetEnv(name)`, `ValidVar(name, value)` | the program's own copy (a List on the heap, a spin lock) | `SetEnvironmentVariableW` |
| `StdHandle(which)` | the descriptor 0, 1 or 2 | `GetStdHandle` |
| `Seek(file, offset, from)`, `ReadAt`, `WriteAt` | `lseek`, `pread64`, `pwrite64` | `SetFilePointerEx` with `ReadFile`/`WriteFile` |
| `Truncate(file, size)`, `Sync(file)` | `ftruncate`, `fsync` | `SetFileInformationByHandle` (FileEndOfFileInfo), `FlushFileBuffers` |
| `MonotonicNs()`, `UnixTimeNs()` | `clock_gettime` | `QueryPerformanceCounter`, `GetSystemTimePreciseAsFileTime` |
| `SleepMs(ms)` | `nanosleep` | `Sleep` |
| `CpuCount()` | `sched_getaffinity` | `GetSystemInfo` |
| `CurrentDir(ref out)` | `getcwd` | `GetCurrentDirectoryW` |
| `SetCurrentDir(path)` | `chdir` | `SetCurrentDirectoryW` |
| `Open(path, mode)` (0 read, 1 create, 2 append, 3 read and write), `Read`, `Write`, `Close` | `openat`, `read`, `write`, `close` | `CreateFileW`, `ReadFile`, `WriteFile`, `CloseHandle` |
| `Stat(path, ref size, ref isDir, ref modifiedNs)` | `statx` | `GetFileAttributesExW` |
| `MakeDir`, `Remove`, `Rename`, `ListDir` | `mkdirat`, `unlinkat`, `renameat2`, `getdents64` | `CreateDirectoryW`, `RemoveDirectoryW`/`DeleteFileW`, `MoveFileExW`, `FindFirstFileW`/`FindNextFileW` |
| `Run(program, args, folder, capture, ref output)` | `pipe2`, `clone`, `dup3`, `chdir`, `execve`, `wait4` | `CreatePipe`, `CreateProcessW`, `WaitForSingleObject`, `GetExitCodeProcess` |
| `Spawn(program, args, pipes, folder, ownEnv, env, ids)`, `ChildTryEnd`, `ChildWaitEnd`, `ChildStop`, `ChildKill`, `ChildRelease`, `FindVar` (okay.process) | `pipe2`, `clone`, `dup3`, `chdir`, `execve`, `pidfd_open`, `ppoll`, `wait4` (WNOHANG), `pidfd_send_signal` or `kill` (SIGTERM, SIGKILL) | `CreatePipe`, `CreateProcessW` (lpEnvironment with CREATE_UNICODE_ENVIRONMENT, lpCurrentDirectory), `WaitForSingleObject`, `GetExitCodeProcess`, `TerminateProcess` (143 or 137) |
| `SignalWatchOpen(set)`, `SignalWatchWait(handle, ms)`, `SignalWatchClose(handle)`, `SendSignal(pid, number)` (okay.os signals) | `rt_sigprocmask` (SIG_BLOCK; the started copy of `Run` and `Spawn` unblocks them), `signalfd4`, `read`, `ppoll`, `close`, `kill` | not supported: -95 |

## okay.net.layer (internal)

Files: `okayscript/okay/net/linux.okay` (Linux system calls) and `okayscript/okay/net/windows.okay` (Winsock, from
`ws2_32.dll`; the compiler imports those names from that DLL, everything else from `kernel32.dll`); both are the module
`okay.net.layer`. Socket addresses are passed as the system's bytes (`sockaddr_in`, `sockaddr_in6`); `Inet6()` gives
the IPv6 family number (10 on Linux, 23 on Windows). Results: 0 or a count, or a negative Linux error number.

| Function | Linux | Windows |
|---|---|---|
| `Start()` | nothing | `WSAStartup` 2.2, once |
| `Socket(family, kind)` | `socket` (close-on-exec) | `WSASocketW` (not inherited) |
| `Connect`, `Bind`, `Listen`, `Accept` | `connect`, `bind`, `listen`, `accept4` | `connect`, `bind`, `listen`, `accept` |
| `Send`, `Recv`, `SendTo`, `RecvFrom` | `sendto` (`MSG_NOSIGNAL`), `recvfrom` | `send`, `recv`, `sendto`, `recvfrom` |
| `Close`, `Shutdown` | `close`, `shutdown` | `closesocket`, `shutdown` |
| `SetNoDelay`, `SetReuseAddress`, `SetV6Only`, `SetBroadcast`, `SocketError` | `setsockopt`/`getsockopt` (`SO_REUSEADDR`, `SO_BROADCAST`) | the same (`SO_EXCLUSIVEADDRUSE` instead of `SO_REUSEADDR`); a UDP `Socket` also gets `WSAIoctl(SIO_UDP_CONNRESET)` off |
| `SetNonBlocking` | `fcntl` | `ioctlsocket(FIONBIO)` |
| `WaitReady`, `WaitConnected` | `ppoll` | `WSAPoll`, and `select` for a connection |
| `Poller*` | `epoll_create1`, `epoll_ctl`, `epoll_pwait`, `eventfd2` | `WSAPoll` over a list, a UDP socket on 127.0.0.1 to wake it |
| `RecvNow`, `SendNow` (the async calls) | `recvfrom`/`sendto` with `MSG_DONTWAIT` | `ioctlsocket` FIONBIO, then `recv`/`send` |
| `Lookup(name, ref out)` (Windows only) | | `GetAddrInfoW`, `FreeAddrInfoW` |

## okay.arch.linux_x64 (low level)

`import okay.arch.linux_x64 as sys` gives direct system calls. It is built into the compiler (no `.okay` file).
Everything in it needs `unsafe`. It is how `okay.core` and `okay.os.layer` reach the operating system; ordinary programs
use `okay.os` and `okay.fs`.

- `sys.Syscall0(n)` to `sys.Syscall6(n, a, b, c, d, e, f)`: a system call with 0 to 6 `long` arguments; returns the
  result (`long`, a negative error number on failure).
- Call-number constants with the Linux x86-64 names: `READ`, `WRITE`, `OPEN`, `CLOSE`, `OPENAT`, `WRITEV`, `GETPID`,
  `EXIT`, `EXIT_GROUP`, `MMAP`, `MUNMAP`, `FUTEX`, `SCHED_YIELD`, `MPROTECT`, `GETDENTS64`, `STATX`, `MKDIRAT`,
  `UNLINKAT`, `RENAMEAT2`, `GETCWD`, `CLOCK_GETTIME`, `NANOSLEEP`, `SCHED_GETAFFINITY`, `PIPE2`, `DUP3`, `CLONE`,
  `EXECVE`, `WAIT4`, `LSEEK`, `PREAD64`, `PWRITE64`, `CHDIR`, and for `okay.net`: `SOCKET`, `CONNECT`, `ACCEPT4`, `SENDTO`, `RECVFROM`, `SHUTDOWN`, `BIND`,
  `LISTEN`, `GETSOCKNAME`, `GETPEERNAME`, `SETSOCKOPT`, `GETSOCKOPT`, `FCNTL`, `PPOLL`, `EPOLL_CREATE1`, `EPOLL_CTL`,
  `EPOLL_PWAIT`, `EVENTFD2`, for `okay.process`: `PIDFD_OPEN`, `PIDFD_SEND_SIGNAL`, and for okay.os signals:
  `RT_SIGPROCMASK` (x86-64 14, arm64 135), `SIGNALFD4` (x86-64 289, arm64 74), `KILL`.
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

## okay.jwt

File: `okayscript/okay/jwt.okay`; `import okay.jwt`. **Implemented** (the format and the claim checks) on linux-x64;
tests `run/jwt_rfc` and `run/jwt_checks`. **Signature checking needs okay.crypto (not yet in the library)**: this
module has no cryptography (rule 18), so it cannot check an HS256 signature by itself. A signature is made and checked
by a function the program passes; until okay.crypto has HMAC-SHA-256, nothing here proves who made a token.

JSON Web Tokens of RFC 7519 in the JWS Compact Serialization of RFC 7515: `header.payload.signature`, each part
base64url without padding (RFC 4648 section 5, through okay.base64's `URL` alphabet with `pad` false). `Decode`
checks the shape and the JSON and keeps the exact signing input; `Verify` runs the caller's check; `Validate` checks
`exp`, `nbf`, `iss` and `aud`; `Encode` builds a token with the caller's signer.

**Refused by `Decode`** (`JwtError`): not three parts (five parts, an encrypted JWE, is named as such), an empty
header, a part that is not strict base64url (`=`, `+`, `/`, a space, a length of 1 more than a multiple of 4, unused
bits set), a header or claims that are not a JSON object (bad JSON, bad UTF-8, a key twice), no `alg` or a non-string
one, a `crit` header (no extension is understood, RFC 7515 4.1.11), and registered claims of the wrong type (`iss`,
`sub`, `jti` not strings; `exp`, `nbf`, `iat` not numbers; `aud` not a string or an array of strings).

**`alg: none`** (an unsigned token) is refused by `Verify` and `Encode`; only `AcceptUnsigned` and `EncodeUnsigned`
take it, on purpose. `Verify` also wants the algorithm the program expects and refuses any other one, so a token
cannot choose its own algorithm.

**Times.** `exp`, `nbf` and `iat` are NumericDates: seconds since 1970-01-01T00:00:00Z, maybe with a fraction.
`Validate` compares them exactly: valid while `now < exp + leeway` and once `now >= nbf - leeway`. The time is the
program's: `os.UnixTimeNs() / 1000000000`.

| Name | Signature | What it does |
|---|---|---|
| `Decode` | `function Decode(string_view text) -> Token throws JwtError` | takes a token apart and checks it as above; the signature is not checked |
| `Token` | `struct Token { dynamic header; dynamic claims; string signature; string signingInput }` | `signature` is the signature's bytes; `signingInput` is `header.payload` as it came (what is signed) |
| `Token` methods | `.Algorithm() -> string_view`, `.HeaderText(name) -> string_view?`, `.Text(name) -> string_view?`, `.Issuer()`, `.Subject()`, `.Id()` | a header parameter or claim that is a string (None when missing or another kind); any claim through `t.claims["name"]` (okay.dynamic) |
| | `.Seconds(name) -> long?`, `.Expires()`, `.NotBefore()`, `.IssuedAt()` | a NumericDate in whole seconds (a fraction rounded down) |
| | `.Audience() -> List<string>`, `.HasAudience(string_view a) -> bool` | `aud` as one string or an array |
| `Verify` | `function Verify<F: (string_view, string_view) => bool>(Token t, string_view algorithm, F check) throws JwtError` | `Unsigned` for `none`, `WrongAlgorithm` when the token names another algorithm, `BadSignature` when `check(signingInput, signature)` is false |
| `AcceptUnsigned` | `function AcceptUnsigned(Token t) throws JwtError` | accepts `alg: none` with an empty signature, on purpose |
| `Checks` | `struct Checks { long now; long leeway; string issuer; string audience; bool needExpiry }`, `Checks(long now, long leeway = 0)` | what `Validate` checks; `""` leaves `issuer` or `audience` unchecked; `needExpiry` (true) refuses a token with no `exp` |
| `Validate` | `function Validate(Token t, Checks c) throws JwtError` | `Expired`, `NotYetValid`, `WrongIssuer`, `WrongAudience`, `MissingClaim(name)` |
| `Header` | `function Header(string_view algorithm) -> dynamic` | `{"alg":algorithm,"typ":"JWT"}` |
| `Encode` | `function Encode<F: (string_view) => string>(dynamic header, dynamic claims, F sign) -> string throws JwtError` | header and claims as JSON (no spaces), base64url, then `sign(signingInput)`'s bytes; `Unsigned` for `alg: none` |
| `EncodeUnsigned` | `function EncodeUnsigned(dynamic claims) -> string throws JwtError` | `{"alg":"none"}` and an empty third part |
| `JwtError` | `enum JwtError { Malformed(string_view why), BadHeader(string why), BadClaims(string why), Unsigned, WrongAlgorithm(string got), BadSignature, Expired, NotYetValid, WrongIssuer, WrongAudience, MissingClaim(string_view name) }` | what went wrong |
| `Describe` | `function Describe(JwtError e) -> string` | `"the token has expired (exp)"` |

The example token of RFC 7519 section 3.1 (its HS256 signature is not checked here: that needs okay.crypto):

```okayscript run
import okay.jwt

function main() {
    string_view text = "eyJ0eXAiOiJKV1QiLA0KICJhbGciOiJIUzI1NiJ9.eyJpc3MiOiJqb2UiLA0KICJleHAiOjEzMDA4MTkzODAsDQogImh0dHA6Ly9leGFtcGxlLmNvbS9pc19yb290Ijp0cnVlfQ.dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk"
    try {
        jwt.Token t = try jwt.Decode(text)
        print($"{t.Algorithm()} {t.Issuer() ?? "none"} {t.Expires() ?? 0} {t.signature.Length()} bytes")
        print(t.claims["http://example.com/is_root"].AsBool())
        try jwt.Validate(t, jwt.Checks(1300819380, 60))
        print("valid within a minute of leeway")
        try jwt.Validate(t, jwt.Checks(1300819440, 60))
    } catch (jwt.JwtError e) {
        print(jwt.Describe(e).AsStr())
    }
    try {
        jwt.Token _bad = try jwt.Decode("eyJhbGciOiJIUzI1NiJ9.e30")
    } catch (jwt.JwtError e) {
        print(jwt.Describe(e).AsStr())
    }
}
```

```output
HS256 joe 1300819380 32 bytes
true
valid within a minute of leeway
the token has expired (exp)
malformed token: two parts (a token has three: header.payload.signature)
```

## okay.supabase

File: `okayscript/okay/supabase.okay`; `import okay.supabase`. **Implemented** on linux-x64 (query building also run
on linux-arm64 and through the Windows stand-ins); tests `run/supabase_query` and `run/supabase_client`. **Not usable
with a hosted Supabase project yet**: those are https only, and okay.http has no TLS, so `NewClient` refuses an
`https://` URL with `NoTls`. It works with any `http://` URL (a local Supabase, or a proxy in front of one). The
client was tested against a stand-in server written for the test, not against real PostgREST or Supabase Auth.

A client for Supabase's REST API (PostgREST, under `/rest/v1`) and its Auth API (GoTrue, under `/auth/v1`) over
okay.http, written from the PostgREST and Supabase Auth API documentation. Every request carries `apikey: <key>` and
`Authorization: Bearer <the user's access token, or the key when there is none>`, on a new connection.

**Queries.** `From(table)` and chained calls build the path: filters `column=operator.value` in the order they are
added (`Eq`, `Neq`, `Gt`, `Gte`, `Lt`, `Lte`, `Like`, `ILike` (`*` stands for `%`), `Is`, `In`, `Contains` (`cs`),
`ContainedBy` (`cd`), `Not`, and any other operator through `Filter`), logic trees (`Or`, `And`, `NotOr`, `NotAnd`
of conditions made by `Condition`, `ConditionIn`, `AllOf`, `AnyOf`, `Negate`), `Select`, `Order`, `Limit`,
`Offset`, `OnConflict`, `Columns`, the `Range` header and `CountExact` (`Prefer: count=exact`). The path is
`/rest/v1/table?select=...&filters...&order=...&limit=...&offset=...&on_conflict=...&columns=...`.

**Encoding.** Inside an `in` list, a `cs`/`cd` array and a condition, a value holding `, . : ( ) * { }`, a double
quote, a backslash or white space, or empty, or the word `null`, goes in double quotes, with `"` and `\` after a
backslash (PostgREST's reserved characters; in `like` and `ilike` conditions a `*` is the wildcard and is not
quoted, and an `is` value is never quoted). A plain filter's value is not quoted. Then names and values are
percent-encoded byte by byte (RFC 3986), all but letters, digits, `- . _ ~` and the syntax characters `( ) , : * !`:
`"` is `%22`, a space `%20`, `{` `%7B`, `é` `%C3%A9`.

**Replies.** REST calls give a `Result`: the status, the body (JSON text), `count` (the total of `Content-Range`, -1
when there is none) and, for a status of 400 or more, `code` and `message` from the error body. An error status is not
thrown: `Check()` throws it as `Api`. Auth calls throw `Api(status, code, message)` for an error status, and parse the
session JSON (`access_token`, `token_type`, `expires_in`, `expires_at`, `refresh_token`, `user`). The access token is a
JWT ([okay.jwt](#okayjwt) reads it; its signature needs okay.crypto).

| Name | Signature | What it does |
|---|---|---|
| `NewClient` | `function NewClient(string_view url, string_view apiKey) -> Client throws SupabaseError` | `http://host[:port][/path]` (a `/` at the end dropped); `NoTls` for `https://`, `BadUrl` otherwise |
| `Client` | `struct Client { string url; string apiKey; string accessToken; long timeout }` | `accessToken` `""`: the key is the bearer; `timeout` in milliseconds per wait (10000) |
| `.Get`, `.Delete` | `.Get(Query q) -> Result`, `.Delete(Query q, bool returnRows = false) -> Result` (both `throws SupabaseError`) | GET the rows; DELETE the rows the filters select |
| `.Insert`, `.Upsert`, `.Update` | `.Insert(Query q, string_view rows, bool returnRows = true) -> Result`, same for `Upsert` and `Update` | POST (`Prefer: return=representation` with `returnRows`); POST with `resolution=merge-duplicates`; PATCH |
| `.Rpc` | `.Rpc(string_view name, string_view args) -> Result` | POST `/rest/v1/rpc/name` with the JSON arguments |
| `.SignUp` | `.SignUp(string_view email, string_view password) -> Session` | POST `/auth/v1/signup`; without a session (email to confirm) `accessToken` is `""` and `user` is the new user |
| `.SignInWithPassword` | `.SignInWithPassword(string_view email, string_view password) -> Session` | POST `/auth/v1/token?grant_type=password` |
| `.Refresh` | `.Refresh(string_view refreshToken) -> Session` | POST `/auth/v1/token?grant_type=refresh_token` |
| `.GetUser` | `.GetUser(string_view token = "") -> User` | GET `/auth/v1/user` with that token (`""`: the client's) |
| `.SignOut`, `.Recover` | `.SignOut(string_view token = "")`, `.Recover(string_view email)` | POST `/auth/v1/logout`; POST `/auth/v1/recover` |
| `From` | `function From(string_view table) -> Query` | a query on a table or view |
| `Query` | `.Select(cols)`, `.Eq/.Neq/.Gt/.Gte/.Lt/.Lte/.Like/.ILike/.Is(col, value)`, `.In/.Contains/.ContainedBy(col, string_view[] values)`, `.Filter/.Not(col, op, value)`, `.Or/.And/.NotOr/.NotAnd(string_view[] conditions)`, `.Order(col, bool descending = false, int nulls = NULLS_DEFAULT)`, `.Limit(n)`, `.Offset(n)`, `.Range(from, to)`, `.CountExact()`, `.OnConflict(cols)`, `.Columns(cols)` | each gives the query back; `NULLS_FIRST`, `NULLS_LAST`; `Range(10, -1)` is `10-` |
| | `.Path() -> string`, `.QueryText() -> string`, `.RangeText() -> string` | the request path, its query string, the `Range` value |
| `Condition`, `ConditionIn` | `function Condition(string_view column, string_view op, string_view value) -> string`, `ConditionIn(column, string_view[] values)` | `age.lt.18`, `id.in.(1,2)` |
| `AllOf`, `AnyOf`, `Negate` | `function AllOf(string_view[] conditions) -> string` | `and(...)`, `or(...)`, `not.` before a condition |
| `Quote`, `Encode`, `AppendEncoded` | `function Quote(string_view v, bool wildcard = false) -> string`, `Encode(string_view text) -> string` | the quoting and the percent-encoding above |
| `TotalOf` | `function TotalOf(string_view contentRange) -> long` | `"0-24/3573458"` gives 3573458; `*` or bad text -1 |
| `Result` | `struct Result { int status; string body; long count; string code; string message }`, `.Ok()`, `.Check()`, `.Json() -> dynamic` | `Json` throws `BadReply` for a body that is not JSON |
| `Session`, `User` | `struct Session { accessToken; refreshToken; tokenType; expiresIn; expiresAt; User user }`, `struct User { id; email; phone; role; dynamic raw }` | `ParseSession(string_view body, bool needToken = true) -> Session` reads one |
| `SupabaseError` | `enum SupabaseError { NoTls, BadUrl(string why), Http(http.HttpError e), Api(int status, string code, string message), BadReply(string why) }` | what went wrong |
| `Describe` | `function Describe(SupabaseError e) -> string` | `"400 invalid_grant: Invalid login credentials"` |

```okayscript run
import okay.supabase

function main() {
    supabase.Query q = supabase.From("people").Select("id,name").Gte("age", "18")
        .In("name", ["Hebdon,John", "Ada"]).Order("age", true, supabase.NULLS_LAST).Limit(10)
    print(q.Path().AsStr())
    string young = supabase.Condition("age", "lt", "18")
    string old = supabase.Condition("age", "gt", "65")
    print(supabase.From("people").Or([young.AsStr(), old.AsStr()]).Path().AsStr())
    try {
        supabase.Client _c = try supabase.NewClient("https://example.supabase.co", "key")
    } catch (supabase.SupabaseError e) {
        print(supabase.Describe(e).AsStr())
    }
}
```

```output
/rest/v1/people?select=id,name&age=gte.18&name=in.(%22Hebdon,John%22,Ada)&order=age.desc.nullslast&limit=10
/rest/v1/people?or=(age.lt.18,age.gt.65)
https needs TLS, which okay.http does not have yet (only http:// URLs work for now)
```

## okay.bigint Products of two numbers of 48 limbs (32-bit digits) or more use Karatsuba's split (2026-12-12; `run/bigint_extras`), smaller ones the schoolbook method.

File: `okayscript/okay/bigint.okay`; `import okay.bigint`. **Implemented** on all three targets (linux-x64 run here;
windows-x64 run with the kernel32 stand-ins; linux-arm64 compiled, its run is unverified). Whole numbers of any size:
`BigInt`, a sign and a magnitude of 32-bit limbs, always normalised (no zero limb at the top; zero is never negative),
so equal numbers have equal fields. Written from Knuth, *The Art of Computer Programming*, volume 2, section 4.3.1
(algorithms A, S, M and D, with D's normalisation, q-hat test and add-back step) and 4.4 (radix conversion).
Multiplication is the schoolbook method (no Karatsuba), so it takes time in proportion to the product of the lengths.
`BigInt` lists `Equality`, `Hashing`, `Copying`, `Ordered` and `Text`: `==`, `<`, `Hash()`, `Copy()` (a `BigInt` owns
its limbs, so assigning one moves it), `print(x)` and `$"{x}"` (decimal) all work. The operators `+ - * / %` and unary
`-` call `Plus`, `Minus`, `Times`, `Divide`, `Remainder` and `Negate`.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Zero`, `FromLong`, `FromULong` | `function FromLong(long v) -> BigInt` | the value | |
| `Parse` | `function Parse(string_view text) -> BigInt throws ParseError` | an optional `+` or `-`, then one or more digits 0-9 (leading zeros allowed; no spaces or `_`) | `ParseError` |
| `ParseHex` | `function ParseHex(string_view text) -> BigInt throws ParseError` | an optional sign, an optional `0x` or `0X`, then hex digits in either case | `ParseError` |
| `ParseError`, `Describe` | `enum ParseError { Invalid(long at, string_view reason) }` | "at byte N: reason" (the offset from 0): `no digits`, `not a decimal digit`, `not a hex digit` | |
| `Sign`, `IsZero`, `IsNegative`, `IsEven`, `IsOdd` | `function Sign(this) -> int` | -1, 0 or 1; the tests | |
| `BitLength` | `function BitLength(this) -> unsigned long` | how many bits \|value\| needs (0 for zero) | |
| `Compare` | `function Compare(this, BigInt other) -> int` | -1, 0 or 1 (what `<` and the others use) | |
| `Plus`, `Minus`, `Times`, `Negate`, `Abs` | `function Plus(this, BigInt other) -> BigInt` | `+`, `-`, `*`, unary `-`, \|x\| | |
| `Divide`, `Remainder`, `DivMod` | `function DivMod(this, BigInt other) -> (BigInt, BigInt)` | the quotient rounded toward zero and the remainder with the dividend's sign, as `/` and `%` on `long` (-7 / 2 is -3, -7 % 2 is -1) | a zero divisor panics, as for `long` |
| `FloorDivMod` | `function FloorDivMod(this, BigInt other) -> (BigInt, BigInt)` | the quotient rounded toward minus infinity and the remainder with the divisor's sign (-7, 2 gives -4, 1) | a zero divisor panics |
| `Pow` | `function Pow(this, unsigned long e) -> BigInt` | this^e by squaring (0^0 is 1) | |
| `Gcd` | `function Gcd(BigInt a, BigInt b) -> BigInt` | the greatest common divisor of \|a\| and \|b\| (Euclid; `Gcd(0, 0)` is 0) | |
| `ShiftLeft`, `ShiftRight` | `function ShiftRight(this, unsigned long n) -> BigInt` | times 2^n; divided by 2^n rounded toward minus infinity (as `>>` on `long`: -1 shifted right stays -1) | |
| `And`, `Or`, `Xor`, `Not`, `Bit` | `function And(this, BigInt other) -> BigInt` | on the two's complement form, where a negative number has endless 1 bits on the left (as `&`, `\|`, `^`, `~` on `long`: -12 & 10 is 0, `Not` is -x - 1); `Bit(k)` is bit k of that form | |
| `ToLong`, `ToULong` | `function ToLong(this) -> long?` | the value, or `None` when it does not fit (also for a negative value in `ToULong`) | |
| `ToText`, `ToHex`, `AppendText` | `function ToHex(this) -> string` | decimal digits; lower-case hex digits of the magnitude with `-` before a negative value and no `0x` | |
| `PowMod` | `function PowMod(this, BigInt exponent, BigInt modulus) -> BigInt` | this^exponent modulo a positive modulus, from 0 to modulus - 1 (2026-12-12; not constant time: not for secrets) | panic: modulus not positive, exponent negative |
| `Sqrt` | `function Sqrt(this) -> BigInt` | the largest whole number whose square is at most the value (Newton's iteration; 2026-12-12) | panic: a negative value |
| `ToDouble` | `function ToDouble(this) -> double` | the value as a double (rounded toward zero beyond 53 bits; infinity past the largest double; 2026-12-12) | |
| `ToTextInBase`, `ParseInBase` | `function ToTextInBase(this, int base) -> string`; `function ParseInBase(string_view text, int base) -> BigInt throws ParseError` | digits in base 2 to 36 (letters a-z above 9, either case when read), `-` for a negative value (2026-12-12) | panic (`ToTextInBase`) or `ParseError` for another base; `ParseError` for a character that is not a digit of the base |

```okayscript run
import okay.bigint

bigint.BigInt f = bigint.FromLong(1)
for (long i = 2; i <= 30; i++) {
    f = f * bigint.FromLong(i)
}
print(f)
print(bigint.FromLong(2).Pow(128))
var (q, r) = f.DivMod(bigint.FromLong(1000000007))
print($"{q} {r}")
print(bigint.FromLong(-7).FloorDivMod(bigint.FromLong(2)))
try {
    print(try bigint.ParseHex("-0xFF") + try bigint.Parse("12x"))
} catch (bigint.ParseError e) {
    print(bigint.Describe(e))
}
print(f.ToLong())
```

```output
265252859812191058636308480000000
340282366920938463463374607431768211456
265252857955421052948361 109361473
(-4, 1)
at byte 2: not a decimal digit
None
```

## okay.decimal

File: `okayscript/okay/decimal.okay`; `import okay.decimal`. **Implemented** on all three targets (linux-x64 run here;
windows-x64 run with the kernel32 stand-ins; linux-arm64 compiled, its run is unverified). Exact decimal numbers for
money and anything else counted in fixed steps: a `Decimal` is units × 10^-scale, the units in a `long` and the scale
from 0 to `MAX_SCALE` (18) digits after the point, so 0.1 + 0.2 is exactly 0.3. Every operation is checked: a result
that does not fit a `long` is `DecimalError.Overflow` in every build, never a wrapped value. A product or quotient
whose middle steps pass a `long` is worked out exactly with okay.bigint. The rounding directions are IEEE 754-2008's
(section 4.3) applied to decimal digits; the rest is our own design. `Decimal` lists `Equality`, `Hashing`, `Ordered`
and `Text`: `==` and `<` compare values across scales (1.5 == 1.50, with equal hashes), and `print` writes the text.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Rounding` | `enum Rounding { HalfEven, HalfUp, Down, Floor, Ceiling, Up }` | to the nearer step with ties to even (banker's) or away from zero; toward zero; toward minus or plus infinity; away from zero | |
| `FromUnits` | `function FromUnits(long units, int scale) -> Decimal throws DecimalError` | units × 10^-scale | `BadScale` |
| `FromLong`, `FromCents` | `function FromCents(long cents) -> Decimal` | a whole number; a count of hundredths (1999 is 19.99) | |
| `Parse` | `function Parse(string_view text) -> Decimal throws DecimalError` | an optional sign, one or more digits, then optionally `.` and 1 to 18 digits; the scale is the number of digits after the point. No exponent, spaces or separators (`.5` and `1.` are refused) | `Invalid(at, reason)`; `Overflow` when the digits do not fit a `long` |
| `Units`, `Scale`, `Sign`, `IsZero` | `function Units(this) -> long` | the parts and tests | |
| `Compare`, `Equals`, `Hash` | `function Compare(this, Decimal other) -> int` | by value across scales | |
| `Add`, `Sub` | `function Add(this, Decimal other) -> Decimal throws DecimalError` | exact; the result has the larger scale | `Overflow` |
| `Negate`, `Abs` | `function Negate(this) -> Decimal throws DecimalError` | | `Overflow` for the smallest `long` |
| `Mul` | `function Mul(this, Decimal other, int resultScale, Rounding mode = Rounding.HalfEven) -> Decimal throws DecimalError` | the product rounded once to `resultScale` digits | `Overflow`, `BadScale` |
| `Div` | `function Div(this, Decimal other, int resultScale, Rounding mode = Rounding.HalfEven) -> Decimal throws DecimalError` | the quotient rounded once, from its exact remainder | `DivideByZero`, `Overflow`, `BadScale` |
| `PercentOf` | `function PercentOf(this, Decimal percent, int resultScale, Rounding mode = Rounding.HalfEven) -> Decimal throws DecimalError` | this × percent / 100 | `Overflow`, `BadScale` |
| `Rescale` | `function Rescale(this, int newScale, Rounding mode = Rounding.HalfEven) -> Decimal throws DecimalError` | exact to more digits, rounded to fewer | `Overflow`, `BadScale` |
| `Allocate` | `function Allocate(this, long parts) -> List<Decimal> throws DecimalError` | `parts` parts at this scale adding up to exactly this; the first ones get one unit more (100.00 in 3 is 33.34, 33.33, 33.33) | `BadShares` for fewer than 1 part |
| `AllocateByRatios` | `function AllocateByRatios(this, long[] ratios) -> List<Decimal> throws DecimalError` | one part per ratio, adding up to exactly this, by the largest-remainder method: each gets the whole units of its exact share, and the units left go one each to the largest remainders (the earlier part on a tie) | `BadShares` for no ratios, a negative one, or a zero sum |
| `ToCents` | `function ToCents(this, Rounding mode = Rounding.HalfEven) -> long throws DecimalError` | the value in hundredths | `Overflow` |
| `ToText`, `AppendText` | `function ToText(this) -> string` | exactly `scale` digits after the point (`-12.50`, `0.005`, `7`) | |
| `DecimalError`, `Describe` | `enum DecimalError { Overflow, DivideByZero, BadScale(int scale), BadShares, Invalid(long at, string_view reason) }` | a sentence for each | |

```okayscript run
import okay.decimal

try {
    decimal.Decimal a = try decimal.Parse("0.1")
    decimal.Decimal b = try decimal.Parse("0.2")
    decimal.Decimal sum = try a.Add(b)
    print($"{sum} {sum == decimal.FromUnits(30, 2) catch a}")
    decimal.Decimal price = try decimal.Parse("19.99")
    decimal.Decimal tax = try decimal.Parse("7.5")
    print(try price.PercentOf(tax, 2))
    print(try decimal.FromLong(1).Div(decimal.FromLong(3), 2, decimal.Rounding.Ceiling))
    decimal.Decimal half = try decimal.Parse("2.5")
    print(try half.Rescale(0))
    decimal.Decimal pot = try decimal.Parse("100.00")
    print(try pot.Allocate(3))
    long[3] ratios = [1, 2, 3]
    print(try decimal.FromCents(1000).AllocateByRatios(ratios))
    print(try decimal.Parse("1.2.3"))
} catch (decimal.DecimalError e) {
    print(decimal.Describe(e))
}
```

```output
0.3 true
1.50
0.34
2
[33.34, 33.33, 33.33]
[1.67, 3.33, 5.00]
at byte 3: not a decimal digit
```

## okay.protobuf

File: `okayscript/okay/protobuf.okay`; `import okay.protobuf`. **Implemented** (built and tested on linux-x64; nothing in it
is target-specific). The Protocol Buffers wire format without a schema, written from the "Encoding" page of the Protocol Buffers
documentation: records of a tag (field number << 3 | wire type) and a value; varints of 7 bits a byte, lowest first,
at most 10 bytes; wire types 0 VARINT, 1 I64, 2 LEN, 5 I32 (3 and 4, groups, are deprecated: the reader skips a whole
group and decodes none); negative `int32`/`int64` as 10-byte varints; ZigZag for `sint32`/`sint64`; field numbers 1 to
2^29 - 1; packed repeated fields as one LEN record. The program knows its own message layout and calls the matching
write or read for each field.

`Writer` (its bytes are the public field `bytes`, or `AsStr()`). A field number of 0 or above `MAX_FIELD` panics (a
mistake in the program).

| Name | Signature | What it does |
|---|---|---|
| `UInt64`, `UInt32`, `Int64`, `Int32`, `SInt64`, `SInt32`, `Bool`, `Enum` | `function UInt64(ref this, unsigned int field, unsigned long v)` (the value's own type for each) | one VARINT record |
| `Fixed32`, `Fixed64`, `SFixed32`, `SFixed64`, `Float`, `Double` | `function Double(ref this, unsigned int field, double v)` | one I32 or I64 record (little-endian) |
| `Bytes`, `String` | `function Bytes(ref this, unsigned int field, string_view v)` | one LEN record |
| `Message` | `function Message(ref this, unsigned int field, Writer sub)` | another Writer's bytes as a LEN record |
| `BeginMessage`, `EndMessage` | `function BeginMessage(ref this, unsigned int field)` | an embedded message written in place: its length goes in front at `EndMessage` (nothing is written twice); they nest. `EndMessage` with none open panics |
| `BeginPacked`, `EndPacked`, `RawVarint`, `RawFixed32`, `RawFixed64` | | a packed field written value by value |
| `PackedUInt64`, `PackedUInt32`, `PackedInt64`, `PackedInt32`, `PackedSInt64`, `PackedSInt32`, `PackedFixed32`, `PackedFixed64`, `PackedFloat`, `PackedDouble` | `function PackedUInt32(ref this, unsigned int field, unsigned int[] values)` | one packed LEN record (nothing for no values) |
| `Tag`, `Clear`, `Length`, `OpenCount` | | a tag alone; empty the writer (keeps its room); its size; open `BeginMessage`s |

`Reader` over a `string_view`. `Next` checks each record whole before anything is read from it, so no input makes it
panic or read outside the bytes; every mistake is a `ReadError` with the byte offset.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Reader` | `Reader(string_view bytes)` | a reader over a whole message | |
| `Next` | `function Next(ref this) -> bool throws ReadError` | moves to the next record (past an unread value: that is how unknown fields are skipped); false at the end | truncated or too-long varints, a length past the end, a cut fixed value, wire type 6 or 7, field 0 or above 2^29 - 1, an end group with no matching start, groups over 64 deep |
| `Number`, `Wire`, `Offset`, `AtEnd` | | the record's field number, `WireType`, the offset of its tag; whether all is read | |
| `ReadUInt64`, `ReadUInt32`, `ReadInt64`, `ReadInt32`, `ReadSInt64`, `ReadSInt32`, `ReadBool`, `ReadEnum` | `function ReadUInt64(this) -> unsigned long throws ReadError` | a VARINT value (the 32-bit ones keep the low 32 bits) | `WrongWireType` for another wire type |
| `ReadFixed32`, `ReadFixed64`, `ReadSFixed32`, `ReadSFixed64`, `ReadFloat`, `ReadDouble` | | an I32 or I64 value | `WrongWireType` |
| `ReadBytes` | `function ReadBytes(this) -> string_view throws ReadError` | a LEN value's bytes (a view of the input; not checked as UTF-8) | `WrongWireType` |
| `ReadMessage` | `function ReadMessage(this) -> Reader throws ReadError` | a reader over an embedded message; its errors keep the outer offsets | `WrongWireType` |
| `ReadPackedVarints`, `ReadPackedUInt32`, `ReadPackedFixed32`, `ReadPackedFixed64` | `function ReadPackedVarints(this, ref List<unsigned long> out) throws ReadError` | a packed field's values added to `out`; an unpacked record of the same field gives its one value | truncated varint; `BadPackedLength` (fixed sizes) |
| `Decode`, `Dump` | `function Decode(string_view message) -> List<Record> throws ReadError` | every record (number, wire type, offset, value or bytes), and the same as text, one line each, to look at a message | as `Next` |
| `ZigZag32`, `ZigZag64`, `UnZigZag32`, `UnZigZag64`, `VarintSize`, `AppendVarint` | | the encodings on their own | |
| `ReadError`, `ErrorKind`, `Describe`, `KindText` | `enum ReadError { Invalid(unsigned long offset, ErrorKind kind) }` | "byte N: what was wrong" | |

```okayscript run
import okay.protobuf
import okay.text

var w = protobuf.Writer()
w.UInt64(1, 150)
w.String(2, "testing")
w.BeginMessage(3)
w.SInt32(1, -2)
w.EndMessage()
print(text.HexEncode(w.AsStr()))
try {
    var r = protobuf.Reader(w.AsStr())
    while (try r.Next()) {
        if (r.Number() == 1) {
            print("id", try r.ReadUInt64())
        } else if (r.Number() == 2) {
            print("name", try r.ReadBytes())
        } else {
            print("skipped field", r.Number(), "at byte", r.Offset())
        }
    }
    var cut = protobuf.Reader("\x12\x07test")
    while (try cut.Next()) {}
} catch (protobuf.ReadError e) {
    print(protobuf.Describe(e))
}
```

```output
089601120774657374696e671a020803
id 150
name testing
skipped field 3 at byte 12
byte 1: a length is more than the bytes left
```

Tests: `run/protobuf_wire` (the Encoding page's examples, boundary values, ZigZag, every writer, in-place and separate
sub-messages), `run/protobuf_read` (the examples read back, packed and unpacked, groups skipped, every error with its
offset, 2000 random records written and read back).

## okay.tiles

File: `okayscript/okay/tiles.okay`; `import okay.tiles`. **Implemented** (built and tested on linux-x64; nothing in it
is target-specific). Web Mercator (EPSG:3857: a sphere of radius 6378137 m) and the XYZ tile grid of web maps, written
from the EPSG:3857 definition, the OpenStreetMap wiki page "Slippy map tilenames" and the Bing Maps "Tile System"
article (quadkeys). Zoom z has 2^z x 2^z tiles, x from 0 at 180 degrees west, y from 0 at the north edge; zoom levels
are 0 to 30. Wherever a tile is found, latitudes are clamped to +-`MAX_LATITUDE` (85.0511287798 degrees, where the
map is square) and longitudes to +-180, so every point falls in a tile (a point on an edge takes the tile east or south
of it; the last row and column take the grid's edges). Tile-taking functions check the tile is on its grid.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Tile` | `struct Tile { int z, long x, long y }` | a tile; prints as `z/x/y`; `Equals` and `Hash` (a `Map` key) | |
| `Bounds` | `struct Bounds { double west, south, east, north }` | an area in degrees, or in metres (west the smallest x, south the smallest y) | |
| `LonLatToMeters`, `MetersToLonLat` | `function LonLatToMeters(double lon, double lat) -> (double, double)` | degrees to EPSG:3857 metres (latitude clamped) and back | |
| `TileAt`, `TileAtMeters` | `function TileAt(double lon, double lat, int z) -> Tile throws TileError` | the tile holding a point | `BadZoom`, `BadCoordinate` (NaN, infinite) |
| `FractionalTile`, `FractionalTileMeters` | `function FractionalTile(double lon, double lat, int z) -> (double, double) throws TileError` | the point on the grid in tiles, 0 to 2^z each way | as `TileAt` |
| `TileBounds`, `TileMeters` | `function TileBounds(Tile t) -> Bounds throws TileError` | a tile's edges in degrees, in metres | `BadTile`, `BadZoom` |
| `Key`, `ParseKey` | `function ParseKey(string_view key) -> Tile throws TileError` | `"z/x/y"` and back | `BadKey` (byte offset), `BadZoom`, `BadTile` |
| `Quadkey`, `QuadkeyToTile` | `function Quadkey(Tile t) -> string throws TileError` | the Bing quadkey (tile 3,5 at level 3 is `"213"`; zoom 0 is `""`) and back | `BadQuadkey` (offset of a character not 0-3, or more than 30) |
| `Parent`, `Children`, `Ancestor` | `function Children(Tile t) -> Tile[4] throws TileError` | one level up; the four one level down in quadkey order; the tile at a lower zoom that holds it | `BadZoom` at the top or bottom of the tree |
| `Covering`, `CoveringMeters` | `function Covering(Bounds box, int z) -> TileRange throws TileError` | the tiles of zoom z over a box, as a `TileRange` (`Count()`, `foreach`, row by row; `minX` ... `maxY`); a box ending exactly on a tile edge does not take the tile past it | `BadBounds` (west > east or south > north: a box across 180 degrees is two boxes), `BadCoordinate`, `BadZoom` |
| `CoveringList` | `function CoveringList(Bounds box, int z, unsigned long cap) -> List<Tile> throws TileError` | the same as a list | `TooManyTiles(count, cap)` before anything is made |
| `GridOf` | `function GridOf(Tile t, unsigned int extent) -> Grid throws TileError` | a tile's own grid of extent x extent units, y down (vector tiles use 4096) | `BadExtent` (not 1 to 2^20), `BadTile` |
| `Grid.Local`, `LocalFraction`, `LocalMeters`, `ToLonLat` | `function Local(this, double lon, double lat) -> (long, long)` | a point's whole-number coordinates in the tile (rounded; points outside the tile go below 0 or past extent), unrounded, from metres; and back to degrees | |
| `Check`, `CheckZoom`, `TilesPerSide`, `ClampLatitude` | | the checks and the grid's size on their own | |
| `TileError`, `Describe` | `enum TileError { BadZoom(long), BadTile(int, long, long), BadCoordinate, BadBounds, BadQuadkey(unsigned long), BadKey(unsigned long), TooManyTiles(unsigned long, unsigned long), BadExtent(unsigned int) }` | the mistake in words | |

Constants: `EARTH_RADIUS` (6378137.0), `HALF_WORLD` (pi times it: 20037508.342789244 m), `MAX_LATITUDE`, `MAX_ZOOM` (30).

```okayscript run
import okay.tiles

try {
    var t = try tiles.TileAt(-79.3832, 43.6532, 10)
    print(t, try tiles.Quadkey(t), try tiles.Parent(t))
    var b = try tiles.TileBounds(t)
    print($"west {b.west:.4} north {b.north:.4}")
    var g = try tiles.GridOf(t, 4096)
    print(g.Local(-79.3832, 43.6532))
    var (x, y) = tiles.LonLatToMeters(-79.3832, 43.6532)
    print($"{x:.1} {y:.1}")
    print(try tiles.QuadkeyToTile("213"))
    print(try tiles.TileAt(0.0, 0.0, 31))
} catch (tiles.TileError e) {
    print(tiles.Describe(e))
}
```

```output
10/286/373 0302231312 9/143/186
west -79.4531 north 43.8345
(815, 2924)
-8836897.4 5411930.0
3/3/5
zoom 31 is outside 0 to 30, or past the top or bottom of the tile tree
```

Tests: `run/tiles_grid` (hand-worked tiles, metres and bounds, the Bing quadkey example, tile-local coordinates, the
grid's edges at zoom 0, 1 and 30, coverings, every error, and 3000 random points checked against their tiles).

## okay.mvt

File: `okayscript/okay/mvt.okay`; `import okay.mvt` (it uses [okay.protobuf](#okayprotobuf)). **Implemented** (built
and tested on linux-x64; nothing in it is target-specific). Mapbox Vector Tiles, written from the Mapbox Vector Tile
Specification 2.1: a tile's layers (name, features, keys, values, extent, version 2), features (optional id, tags,
type, geometry) and values (string, float, double, int64, uint64, sint64, bool); geometry as MoveTo/LineTo/ClosePath
commands with ZigZag-encoded differences from a cursor, in whole-number tile coordinates (x right, y down). An exterior
ring has a positive area by the surveyor's formula (it looks clockwise with y down), an interior ring a negative one.
The writer takes coordinates already in tile space (`okay.tiles` `Grid.Local` makes them) and does not clip or simplify.
It does what the specification says an encoder must or should: drops repeated consecutive points and a ring's closing
point, drops lines of fewer than 2 points and rings of fewer than 3 points or of no area (and the holes of a dropped
exterior ring), turns each ring to its role's winding, and keeps each key and value once per layer.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Point` | `struct Point { int x, int y }` | a point on the tile's grid | |
| `Value` | `enum Value { Text(string s), Float(float f), Double(double d), Int(long i), UInt(unsigned long u), SInt(long z), Bool(bool b) }` | a property's value (`Int` is int64, `SInt` sint64) | |
| `GeomType` | `enum GeomType : unsigned int { Unknown, Point, LineString, Polygon }` | the feature types (0 to 3) | |
| `Feature` | `mvt.Feature()`; fields `hasId`, `id`, `type`, `parts` (`List<List<Point>>`), `exterior` (`List<bool>`), `keys`, `values` | a feature; `parts` holds all points in one part, or one part per line or ring; `exterior` says which rings are exterior | |
| `Feature.AddPoint`, `AddLine`, `AddPolygon`, `AddHole` | `function AddPolygon(ref this, Point[] ring)` | geometry (several of one kind make a multi-geometry; a hole belongs to the polygon before it) | |
| `Feature.SetId`, `Set`, `Get` | `function Set(ref this, string_view key, Value v)`, `function Get(this, string_view key) -> Value?` | the id; a property; a property's value | |
| `LayerBuilder` | `LayerBuilder(string_view name, unsigned int extent = 4096)` | a layer being built; `FeatureCount`, `KeyCount`, `ValueCount` | |
| `LayerBuilder.Add` | `function Add(ref this, Feature f) throws BuildError` | encodes the feature into the layer | `MixedGeometry`, `HoleWithoutPolygon`, `EmptyGeometry` (nothing left to write), `CoordinateOutOfRange` (beyond +-2^29); nothing is added |
| `TileBuilder` | `TileBuilder()`; `function AddLayer(ref this, LayerBuilder layer) throws BuildError`; `AsStr()`, `Length()` | the tile's bytes, layer by layer | `EmptyLayer`, `DuplicateLayer` (a name used twice), `BadExtent` (0) |
| `Decode` | `function Decode(string_view bytes) -> Tile throws DecodeError` | `Tile { List<Layer> layers }`, `Layer { name, version, extent, features }`, each `Feature` with its points (rings without the closing point), ring roles from their areas, and properties; unknown fields are skipped | `DecodeError.Wire` (okay.protobuf's error), or `Invalid(offset, reason)`: an unknown command id, a count past the end, a ClosePath with a count other than 1, a MoveTo or LineTo of count 0, geometry that breaks its type's rules, a first ring that is not exterior, coordinates past 32 bits, an unknown value type or a value with no type or two, tags not in pairs or past the keys or values, no geometry, a geometry type above 3, a layer with no name, a version other than 1 or 2, extent 0, two layers of one name |
| `RingArea2`, `Command` | `function RingArea2(Point[] ring) -> long` | twice a ring's signed area (surveyor's formula; positive is exterior); a command integer | |
| `BuildError`, `DescribeBuild`, `DecodeError`, `Describe` | | the mistakes in words | |

```okayscript run
import okay.mvt
import okay.text

var park = mvt.Feature()
mvt.Point[4] ring = [mvt.Point { x = 3, y = 6 }, mvt.Point { x = 20, y = 34 }, mvt.Point { x = 8, y = 12 }, mvt.Point { x = 3, y = 6 }]
park.AddPolygon(ring)  // given anticlockwise and closed: the writer turns it and drops the closing point
park.SetId(42)
park.Set("name", mvt.Value.Text(string("park")))
var layer = mvt.LayerBuilder("parks")
var tile = mvt.TileBuilder()
try {
    try layer.Add(park)
    try tile.AddLayer(layer)
} catch (mvt.BuildError e) {
    print(mvt.DescribeBuild(e))
}
print(text.HexEncode(tile.AsStr()))
try {
    var t = try mvt.Decode(tile.AsStr())
    ref var f = t.layers.At(0).features.At(0)
    print(t.layers[0].name, f.type, f.id, f.parts[0], f.exterior[0], f.Get("name"))
    var broken = try mvt.Decode("\x1a\x05\x0a\x01")
    print(broken.layers.Length())
} catch (mvt.DecodeError e) {
    print(mvt.Describe(e))
}
```

```output
1a2f0a057061726b731213082a120200001803220909060c120a0c182c0f1a046e616d6522060a047061726b2880207802
parks Polygon 42 [(3, 6), (8, 12), (20, 34)] true Has(Text(park))
byte 1: a length is more than the bytes left
```

Tests: `run/mvt_encode` (the specification's geometry examples to the exact command integers, a whole tile worked by
hand, cleaning and turning of rings and lines, key and value de-duplication, what the writer refuses), `run/mvt_decode`
(the examples read back with properties and ring roles, 400 random features written and read back, 32 malformed
tiles with their errors, and the defaults and skipped extensions).

## okay.geometry

File: `okayscript/okay/geometry.okay`; `import okay.geometry`. **Implemented** on all three targets (tests
`run/geometry_area`, `geometry_simplify`, `geometry_clip`, `geometry_rings`). Planar geometry on `double` coordinates
(geography on the sphere is not here). y grows **up**: a counter-clockwise ring (y up) has a positive signed area and
looks clockwise on a y-down screen or tile. A ring is a `List<Point>` whose last point equals its first; area, centroid
and point-in-polygon also take one that is not closed. Functions that build rings (simplify, clip, assemble) give
closed rings and drop rings left with fewer than 3 distinct corners or a zero area. NaN coordinates: areas and
lengths become NaN, `Box.Expand` skips them, a point with one is never inside, `CheckRing` says `NotFinite`.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Point` | `struct Point { double x, y }` | a point; `==`, `Copy`, `Hash` (-0.0 equals 0.0, so it can be a Map key); prints `(x, y)` | |
| `Box` | `struct Box { double minX, minY, maxX, maxY }` | closed axis-aligned box; `IsEmpty`, `Width`, `Height`, `Area`, `Center`, `Expand(ref this, Point)`, `ExpandBox`, `Union`, `Intersects` (touching counts), `Contains(Point)`, `ContainsBox`, `Buffer(margin)`; prints `[minX, minY, maxX, maxY]` | |
| `EmptyBox`, `BoxOf`, `PolygonBox` | `function BoxOf(Point[] pts) -> Box` | the empty box (min above max); the box of points; of a polygon's exterior | |
| `Line`, `Ring`, `Polygon`, `MultiPolygon`, `PolygonOf` | `type Ring = List<Point>`; `struct Polygon { List<Point> exterior; List<List<Point>> holes }`; `type MultiPolygon = List<Polygon>` | the shapes; `PolygonOf(own exterior)` has no holes | |
| `SignedArea`, `WindingOf`, `Reverse` | `function SignedArea(Point[] ring) -> double` | shoelace area (positive counter-clockwise); `Winding.CounterClockwise`, `Clockwise` or `Flat`; turn a point list round in place | |
| `PolygonArea`, `Orient` | `function Orient(ref Polygon p, bool exteriorCounterClockwise = true)` | exterior area less the holes'; wind the exterior one way and the holes the other | |
| `Centroid`, `RingCentroid`, `Length` | `function Centroid(Polygon p) -> Point?` | area-weighted centre (holes taken out); `None` for zero or NaN area; a line's length | |
| `Locate`, `LocateInRing`, `ContainsPoint` | `function Locate(Point p, Polygon poly) -> Location` | even-odd rule: `Location.Inside`, `Boundary` (on an edge or a hole's edge, by an exact zero cross product) or `Outside` (also inside a hole); `ContainsPoint` is Inside or Boundary | |
| `SimplifyDouglasPeucker` | `function SimplifyDouglasPeucker(Point[] line, double tolerance) -> List<Point>` | Douglas & Peucker (1973), iterative (no deep recursion); keeps the ends and points farther than `tolerance` from the segment between kept points (one exactly at it is dropped) | |
| `SimplifyVisvalingam` | `function SimplifyVisvalingam(Point[] line, double minArea) -> List<Point>` | Visvalingam & Whyatt (1993): drops the smallest effective-area point while below `minArea`, neighbours updated (a recomputed area below the dropped one's takes that area); a priority queue | |
| `Simplifier`, `SimplifyLine`, `SimplifyRing`, `SimplifyPolygon` | `function SimplifyPolygon(Polygon p, Simplifier how, double tolerance) -> Polygon?` | either method; rings stay closed and collapse to an empty list; a polygon is `None` when its exterior collapses, collapsed holes are dropped | |
| `ClipRing`, `ClipPolygon` | `function ClipPolygon(Polygon p, Box box, double buffer = 0.0) -> Polygon?` | Sutherland & Hodgman (1974) against the box grown by `buffer`; a concave ring that leaves and comes back stays ONE ring joined by zero-width edges along the box (as the method gives); `None` when nothing is left | |
| `ClipLine` | `function ClipLine(Point[] line, Box box, double buffer = 0.0) -> List<List<Point>>` | Liang & Barsky (1984); one piece per stretch inside the box; corner touches and NaN segments give nothing | |
| `SegmentsIntersect`, `RingSelfIntersects` | `function RingSelfIntersects(Point[] ring) -> bool` | closed segments share a point; a ring crosses, touches or folds back on itself (every edge pair: O(n^2)) | |
| `CheckRing`, `CheckPolygon` | `function CheckRing(Point[] ring) -> RingCheck` | the first of `NotFinite`, `TooFewPoints` (under 4 with the closing one), `NotClosed`, `ZeroArea`, `SelfIntersecting`, else `Valid`; holes are not checked against the exterior | |
| `AssembleRings` | `function AssembleRings(List<List<Point>> pieces) -> RingAssembly` | joins unordered pieces whose ends meet (any direction) into closed rings; `RingAssembly { rings, unclosed }` (`unclosed`: input indexes of pieces in no ring, sorted). Where more than two pieces meet the first fitting one is taken | |
| `BuildPolygons` | `function BuildPolygons(List<List<Point>> outerPieces, List<List<Point>> innerPieces) -> PolygonBuild` | OpenStreetMap multipolygons: rings from both sets, each inner ring into the smallest outer that contains it (its first point not on that outer's edge decides); exteriors counter-clockwise, holes clockwise; `PolygonBuild { polygons, unclosedOuter, unclosedInner, orphanInner }` | |

```okayscript run
import okay.geometry as g

List<g.Point> sq = List<g.Point>()
sq.Push(g.Point(0.0, 0.0))
sq.Push(g.Point(4.0, 0.0))
sq.Push(g.Point(4.0, 4.0))
sq.Push(g.Point(0.0, 4.0))
sq.Push(g.Point(0.0, 0.0))
var poly = g.PolygonOf(sq.Copy())
print($"{g.PolygonArea(poly)} {g.WindingOf(sq.Items())} {g.Locate(g.Point(4.0, 1.0), poly)}")
var clipped = g.ClipPolygon(poly, g.Box(2.0, 2.0, 10.0, 10.0))
if (clipped is Has(c)) {
    print(c.exterior)
}
List<g.Point> zig = List<g.Point>()
zig.Push(g.Point(0.0, 0.0))
zig.Push(g.Point(1.0, 0.1))
zig.Push(g.Point(2.0, -0.1))
zig.Push(g.Point(3.0, 5.0))
zig.Push(g.Point(4.0, 0.0))
print(g.SimplifyDouglasPeucker(zig.Items(), 0.5))
```

```output
16.0 CounterClockwise Boundary
[(2.0, 2.0), (4.0, 2.0), (4.0, 4.0), (2.0, 4.0), (2.0, 2.0)]
[(0.0, 0.0), (2.0, -0.1), (3.0, 5.0), (4.0, 0.0)]
```

## okay.spatial

File: `okayscript/okay/spatial.okay`; `import okay.spatial` (it uses okay.geometry's `Box` and `Point`). **Implemented**
on all three targets (tests `run/spatial_rtree`, which checks every query against a brute-force scan of 2,000 random
boxes, and `run/spatial_geohash`). An R-tree of boxes with values, and geohash cells.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `RTree<T>` | `RTree<T>(unsigned long maxEntries = 16)` | an R-tree (Guttman 1984), M children per node at most, m = max(2, 2M/5) at least; entries are numbered in the order they were added | `maxEntries` under 4 panics |
| `Insert` | `function Insert(ref this, geo.Box box, own T value)` | ChooseLeaf (least enlargement) and the quadratic split | |
| `Remove` | `function Remove(ref this, geo.Box box, T value) -> bool` | takes out the first entry with this box and value (`==` on T); CondenseTree puts back the entries of nodes left under m; false when there is none. A removed value's memory stays until the tree ends | |
| `Search`, `SearchPoint` | `function Search(this, geo.Box box) -> List<T>` | the values whose boxes intersect `box` (touching counts) / contain the point, in the tree's order (copies) | |
| `Nearest` | `function Nearest(this, geo.Point p, unsigned long k) -> List<T>` | the k values with boxes nearest to p, nearest first, ties in entry order (best-first search, Hjaltason & Samet 1999); distance 0 inside a box | |
| `Length`, `Height`, `Bounds`, `CheckShape` | `function CheckShape(this) -> bool` | entries; levels (1: the root is a leaf); box of everything; Guttman's invariants (one leaf depth, fill m to M, exact boxes) | |
| `BulkLoad` | `function BulkLoad<T>(geo.Box[] boxes, own List<T> values, unsigned long maxEntries = 16) -> RTree<T>` | Sort-Tile-Recursive packing (Leutenegger, Lopez & Edgington 1997), with even shares per slice and node so every node holds at least m; the tree then takes Insert and Remove | lists of different lengths panic |
| `BoxDistance2` | `function BoxDistance2(geo.Box b, geo.Point p) -> double` | squared distance from p to the box (0 inside) | |
| `GeohashEncode` | `function GeohashEncode(double latitude, double longitude, long precision) -> string throws GeohashError` | 1 to 12 characters; bits alternate longitude, latitude; a value on a cell edge goes to the north or east cell | `BadPrecision`, `OutOfRange` (also NaN) |
| `GeohashDecode` | `function GeohashDecode(string_view hash) -> geo.Box throws GeohashError` | the cell: x longitude, y latitude; `Center()` is the decoded point; capital letters are read as small ones | `Empty`, `TooLong` (over 12), `BadCharacter(position)` (from 1; a, i, l, o are not digits) |
| `GeohashAdjacent`, `GeohashNeighbours` | `function GeohashAdjacent(string_view hash, long dx, long dy) -> string? throws GeohashError` | the cell dx east, dy north (longitude wraps; past a pole `None`); the 8 around, N, NE, E, SE, S, SW, W, NW, without those past a pole | as `GeohashDecode` |
| `GeohashError`, `DescribeGeohashError` | `enum GeohashError { BadPrecision(long), OutOfRange, Empty, TooLong(long), BadCharacter(long) }` | the reason in words | |

```okayscript run
import okay.spatial
import okay.geometry as geo

spatial.RTree<long> t = spatial.RTree<long>()
t.Insert(geo.Box(0.0, 0.0, 1.0, 1.0), 10)
t.Insert(geo.Box(5.0, 5.0, 6.0, 6.0), 20)
t.Insert(geo.Box(0.5, 0.5, 3.0, 3.0), 30)
print(t.Search(geo.Box(0.8, 0.8, 0.9, 0.9)).Length())
print(t.Nearest(geo.Point(4.0, 4.0), 2))
try {
    print(try spatial.GeohashEncode(57.64911, 10.40744, 11))
    print(try spatial.GeohashNeighbours("s"))
    print(try spatial.GeohashDecode("ezs4a"))
} catch (spatial.GeohashError e) {
    print(spatial.DescribeGeohashError(e))
}
```

```output
2
[20, 30]
u4pruydqqvj
[u, v, t, m, k, 7, e, g]
character 5 is not a geohash digit
```

## okay.jobs

File: `okayscript/okay/jobs.okay`; `import okay.jobs`. Status: **Implemented**, tested on all three targets
(`run/jobs_cron`, `run/jobs_queue`). Scheduled tasks and a job queue for long-running programs. Written from the POSIX
crontab description (five fields; `*`, numbers, ranges, lists; when both day fields are restricted a day matching
either is due) plus the usual extensions (steps, names, 7 for Sunday, @shorthands); the rest is our own design on
okay.sync.

**Cron.** Five fields separated by spaces or tabs: minute (0-59), hour (0-23), day of month (1-31), month (1-12 or
`jan`-`dec`), day of week (0-7 or `sun`-`sat`; 0 and 7 are Sunday). Each field is a comma-separated list of `*`, `v`,
`a-b`, each with an optional step `/n` (`*/15`, `1-10/3`; `5/20` is 5 to the field's end every 20). Names are in any
case. The shorthands `@yearly` (`@annually`), `@monthly`, `@weekly`, `@daily` (`@midnight`) and `@hourly` stand for
their usual five fields. When both day fields are restricted (neither is exactly `*`; `*/2` counts as restricted), a day
matching either is due; otherwise only the restricted one counts. Times are UTC.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `ParseCron` | `function ParseCron(string_view text) -> Cron throws CronError` | parses a cron expression | `CronError` |
| `Cron.Next` | `function Next(this, long afterSeconds) -> long?` | the first minute strictly after `afterSeconds` (Unix seconds) at which it runs; `None` when there is none in the next 28 years (`0 0 30 2 *`) | |
| `Cron.Matches` | `function Matches(this, time.DateTime t) -> bool` | whether the minute of `t` is one it runs at | |
| `CronError` | `public enum CronError { FieldCount(long found), BadValue(CronField), OutOfRange(CronField), BadRange(CronField), BadStep(CronField), BadShorthand }` | what is wrong, with the field | |
| `CronField`, `FieldName` | `public enum CronField { Minute, Hour, DayOfMonth, Month, DayOfWeek }` | the field, and its name ("day of month") | |
| `CronErrorText` | `function CronErrorText(CronError e) -> string` | the error in words, field first: `hour: a value outside 0-23` | |
| `Schedule` | `public struct Schedule` | a Cron schedule or a fixed interval; `NextMs(afterMs) -> long?` | |
| `OnCron`, `CronSchedule` | `function CronSchedule(string_view expression) -> Schedule throws CronError` | a Cron schedule (times in Unix milliseconds, UTC) | `CronError` |
| `Every` | `function Every(long ms) -> Schedule` | every `ms` milliseconds after the time the task was last due | panic below 1 |
| `Scheduler` | `public struct Scheduler`, `constructor()` | named tasks on schedules, run by the caller | |
| `Add` | `function Add(ref this, string_view name, Schedule when, own () => void run)` | adds a task (a function value that keeps what it uses, `own () => ..`, and handles its own errors); a name already there is replaced | |
| `RunDue` | `function RunDue(ref this, long nowMs) -> long` | runs each task that is due at `nowMs`, once (a task that was due several times while nobody called runs once); how many ran. A task is first due at its schedule's first time after the first `RunDue` that sees it | |
| `NextDueMs` | `function NextDueMs(ref this, long nowMs) -> long?` | the earliest time a task is due, to sleep until | |
| `Runs`, `Remove`, `Length` | `function Runs(this, string_view name) -> long` | how many times a task ran (-1: none of that name); remove a task; how many | |
| `JobQueue<T>` | `public struct JobQueue<T>`, `constructor(RetryPolicy retry = RetryPolicy())` | jobs carrying a `T` (which must have `Copy()`), safe from any thread | |
| `RetryPolicy` | `public struct RetryPolicy { maxAttempts = 5, baseDelayMs = 1000, maxDelayMs = 300000 }` | at most `maxAttempts` attempts; the wait after attempt n is `baseDelayMs * 2^(n-1)`, at most `maxDelayMs` (no random spread); `DelayMs(attempts)` | |
| `Job<T>` | `public struct Job<T> { id, payload, attempts, readyAtMs, lastError }` | one job: its number (from 1), what it carries, attempts made, when it may run next, the last failure's reason | |
| `Outcome` | `public enum Outcome { Done, Retry(string reason), Fail(string reason) }` | what a handler says: done; failed, try again after the back-off (dead after `maxAttempts`); failed for good (dead now) | |
| `Submit`, `SubmitAt` | `function Submit(this, own T payload) -> long` | adds a job (that may run at once, or from `readyAtMs`); its id, -1 once closed | |
| `WorkOn` | `function WorkOn<T>(JobQueue<T> q, (Job<T>) => Outcome handler)` | works the queue on the calling thread until it is closed and empty, or stopped. Several threads: `thread.Each(4, 4, (a, b) => jobs.WorkOn(q, (j) => ..))`, or `spawn` a function given a `sync.Shared<jobs.JobQueue<T>>` (the handler is made on each worker's own thread, so the thread checker sees what it uses) | |
| `Take`, `Finish` | `function Take(this, long nowMs) -> Job<T>?` | by hand, on a clock you choose: the oldest job ready at `nowMs`; `Finish(job, outcome, nowMs)` reports it | |
| `Close`, `Stop` | `function Close(this)` | `Close`: no more jobs (Submit gives -1), workers end once nothing waits or runs, retries included; `Stop`: workers end after their current job, waiting jobs stay | |
| `Waiting`, `Running`, `Completed`, `Retried` | `function Completed(this) -> long` | counts (Retried: attempts put back to wait) | |
| `DeadLetters` | `function DeadLetters(this) -> List<Job<T>>` | copies of the jobs that kept failing (or said Fail), oldest first | |

```okayscript run
module jobs_example
import okay.jobs
import okay.thread
import okay.time

function main() {
    try {
        var c = try jobs.ParseCron("0 0 29 2 *")
        time.DateTime t = time.DateTime()
        time.ParseIso("2026-03-01T00:00:00Z", ref t)
        print(time.FromUnix(c.Next(t.UnixSeconds()) ?? 0).Iso())
        var _bad = try jobs.ParseCron("0 24 * * *")
    } catch (jobs.CronError e) {
        print(jobs.CronErrorText(e))
    }
    var q = jobs.JobQueue<long>(jobs.RetryPolicy { maxAttempts = 3, baseDelayMs = 1, maxDelayMs = 4 })
    for i in 1..6 {
        q.Submit(i as long)
    }
    q.Close()
    thread.Each(2, 2, (a, b) => jobs.WorkOn(q, (job) => {
        if (job.payload == 4) {
            return jobs.Outcome.Retry(string("four never works"))
        }
        return jobs.Outcome.Done
    }))
    print(q.Completed())
    foreach (d in q.DeadLetters()) {
        print($"job {d.id}: {d.attempts} attempts, {d.lastError.AsStr()}")
    }
}
```

```output
2028-02-29T00:00:00Z
hour: a value outside 0-23
4
job 4: 3 attempts, four never works
```

## okay.metrics

File: `okayscript/okay/metrics.okay`; `import okay.metrics`. Status: **Implemented**, tested on all three targets
(`run/metrics_prometheus`). Counters, gauges and histograms with labels that many threads update at once (atomic
operations, no lock on the update path), a `Registry` that writes them in the Prometheus text exposition format 0.0.4
(written from its public description), and a `Health` registry of named checks. The program serves both on its own
router: `/metrics` with content type `text/plain; version=0.0.4` and `reg.Text()`, `/health` with
`report.HttpStatus()` and `report.Json()`.

Format: per family `# HELP name text` (`\` and line breaks escaped as `\\` and `\n`), `# TYPE name counter|gauge|histogram`,
then `name{label="value",...} number` per sample (in label values `\`, `"` and line breaks escaped); a histogram writes
`name_bucket{...,le="bound"}` with cumulative counts, then `le="+Inf"` (the count), `name_sum` and `name_count`. Special
values are `+Inf`, `-Inf`, `NaN`. Families in the order registered, samples in the order first used. Metric names are
`[a-zA-Z_:][a-zA-Z0-9_:]*`; label names `[a-zA-Z_][a-zA-Z0-9_]*`, not starting with `__`, and not `le` on a histogram.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Registry` | `public struct Registry`, `constructor()` | the metrics of a program; safe from any thread | |
| `Counter`, `Gauge` | `function Counter(this, string_view name, string_view help) -> Counter throws MetricError` | registers a metric without labels | `BadName`, `Duplicate` |
| `Histogram` | `function Histogram(this, string_view name, string_view help, double[] bounds) -> Histogram throws MetricError` | registers a histogram with these upper bounds (`+Inf` is added by itself) | `BadName`, `Duplicate`, `BadBuckets` (not finite and strictly increasing, or none) |
| `CounterFamily`, `GaugeFamily`, `HistogramFamily` | `function CounterFamily(this, string_view name, string_view help, string_view[] labels) -> CounterFamily throws MetricError` (`HistogramFamily` also takes `double[] bounds`) | a metric with labels | as above, `BadLabelName` |
| `...Family.With` | `function With(this, string_view[] values) -> Counter` | the sample of one set of label values (in the order of the names), made on first use | panic when the number of values is not the number of names |
| `Text` | `function Text(this) -> string` | every metric in the text format | |
| `Counter` | `Inc()`, `Add(unsigned long n)`, `Value() -> unsigned long`, `Clone()` | a whole number that only goes up; copies (`Clone`) are the same counter, to hand to threads | |
| `Gauge` | `Set(double)`, `Add(double)`, `Inc()`, `Dec()`, `Value() -> double`, `Clone()` | a number that goes up and down (`Add` is a compare-and-exchange loop) | |
| `Histogram` | `Observe(double v)`, `Count()`, `Sum()`, `Clone()` | counts `v` in the first bucket whose bound is at or above it (a value equal to a bound is in that bucket) | |
| `MetricError`, `MetricErrorText` | `public enum MetricError { BadName, BadLabelName, Duplicate, BadBuckets }` | what is wrong, and in words | |
| `Health` | `public struct Health`, `constructor()` | named checks; belongs to the thread that serves `/health` | |
| `Health.Add` | `function Add(ref this, string_view name, own () => CheckResult check)` | adds a check (a function value that keeps what it uses); a name already there is replaced | |
| `Ok`, `Fail`, `CheckResult` | `function Ok(string_view message = "") -> CheckResult` | what a check says: `{ ok, message }` | |
| `Health.Run` | `function Run(this) -> HealthReport` | runs every check in the order added; the report is ok only when all are | |
| `HealthReport.HttpStatus`, `Json` | `function Json(this) -> string` | 200 or 503; `{"status":"ok"\|"fail","checks":{"name":{"status":..,"message":..},..}}` (RFC 8259 escaping) | |

```okayscript run
module metrics_example
import okay.metrics

function main() {
    var reg = metrics.Registry()
    try {
        var reqs = try reg.CounterFamily("http_requests_total", "Requests served.", ["code"])
        reqs.With(["200"]).Add(2)
        var lat = try reg.Histogram("latency_seconds", "Time to answer.", [0.5, 1.0])
        lat.Observe(0.5)
        lat.Observe(3.0)
    } catch (metrics.MetricError e) {
        print(metrics.MetricErrorText(e))
    }
    print(reg.Text().AsStr())
    var health = metrics.Health()
    health.Add("database", own () => metrics.Fail("no connection"))
    var report = health.Run()
    print(report.HttpStatus())
    print(report.Json())
}
```

```output
# HELP http_requests_total Requests served.
# TYPE http_requests_total counter
http_requests_total{code="200"} 2
# HELP latency_seconds Time to answer.
# TYPE latency_seconds histogram
latency_seconds_bucket{le="0.5"} 1
latency_seconds_bucket{le="1.0"} 1
latency_seconds_bucket{le="+Inf"} 2
latency_seconds_sum 3.5
latency_seconds_count 2

503
{"status":"fail","checks":{"database":{"status":"fail","message":"no connection"}}}
```

## okay.cache

File: `okayscript/okay/cache.okay`; `import okay.cache`. Status: **Implemented**, tested on all three targets
(`run/cache_lru`). `Cache<K, V>`: an in-memory cache of at most a given number of entries; when full, a new key drops
the entry used longest ago (least recently used); an entry may also expire a time after it was put. Built on okay.collections'
`Map` (key to slot) and one `List` of slots linked in the order of use, so get, put and eviction take constant time
apart from hashing. Expired entries are dropped when looked at, or by `PurgeExpired`. Times are nanoseconds on one clock:
the plain calls read `os.MonotonicNs()`, the `...At` calls take the time from the caller. K needs `Hash`, `==` and
`Copy()`; V needs `Copy()` (`Get` gives a copy). One thread's value: share it inside a `sync.Mutex`.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Cache<K, V>` | `constructor(unsigned long maxEntries, long ttlNs = 0)` | at most `maxEntries` entries, each living `ttlNs` nanoseconds after it is put (0: until dropped) | panic for 0 entries |
| `Get`, `GetAt` | `function Get(ref this, K key) -> V?` | a copy of the value, now the most recently used; `None` when missing or expired (a miss) | |
| `Put`, `PutFor`, `PutAt` | `function Put(ref this, K key, own V value) -> bool` | puts or replaces the value (with the cache's time to live, `PutFor`'s own, or `PutAt(key, value, nowNs, ttlNs)`); it becomes the most recent; `true` when the least recently used entry was dropped for it | |
| `Contains`, `ContainsAt` | `function Contains(ref this, K key) -> bool` | there and not expired; not counted, order kept | |
| `Remove`, `Clear` | `function Remove(ref this, K key) -> bool` | removes one entry (`false` when missing); removes all (the counts stay) | |
| `PurgeExpired` | `function PurgeExpired(ref this, long nowNs) -> unsigned long` | drops every expired entry; how many | |
| `Keys` | `function Keys(this) -> List<K>` | the keys, most recently used first | |
| `Length`, `Capacity` | `function Length(this) -> unsigned long` | entries now; the bound | |
| `Hits`, `Misses`, `Evictions`, `Expirations` | `function Hits(this) -> unsigned long` | gets that found a live entry; gets that did not; entries dropped for room; entries dropped because they expired | |

```okayscript run
import okay.cache

var c = cache.Cache<long, string>(2)
c.Put(1, string("one"))
c.Put(2, string("two"))
print(c.Get(1) ?? string("missing"))
c.Put(3, string("three"))
print(c.Get(2) ?? string("missing"))
var t = cache.Cache<long, long>(8, 100)
t.PutAt(7, 49, 0, 100)
print(t.GetAt(7, 99) ?? -1)
print(t.GetAt(7, 100) ?? -1)
print($"{c.Hits()} {c.Misses()} {c.Evictions()}")
```

```output
one
missing
49
-1
1 1 1
```

## okay.osm

File: `okayscript/okay/osm.okay`; `import okay.osm` (it uses [okay.protobuf](#okayprotobuf) and [okay.io](#okayio)).
**Implemented** for raw blocks (built and tested on linux-x64, linux-arm64 and the Windows stand-ins; nothing in it is
target-specific); **Incomplete** for compressed blocks, which need a `Decompressor` that the library does not have yet.
OpenStreetMap `.osm.pbf` files, written from the OpenStreetMap wiki page "PBF Format" (its fileformat.proto and
osmformat.proto field numbers). A file is a run of blocks: a 4-byte big-endian length, a BlobHeader (type 1,
indexdata 2, datasize 3) and a Blob (raw 1, raw_size 2, zlib_data 3, lzma_data 4, OBSOLETE_bzip2_data 5, lz4_data 6,
zstd_data 7). The first block is "OSMHeader", the others "OSMData"; other types are skipped. A BlobHeader must be less
than 64 KiB and a Blob less than 32 MiB. Required features other than "OsmSchema-V0.6", "DenseNodes" and
"HistoricalInformation" are refused. Coordinates are `offset + granularity * value` nanodegrees (granularity 100 and
offsets 0 when not given); times are `timestamp * date_granularity` milliseconds.

The reader reads one block at a time (memory: one block and its lists) and gives one element at a time in
`r.element`, whose lists are reused. Tags, member roles and user names are **views** into the block's string table:
they are good until the next `Next` (copy them with `string(..)` to keep them). Zlib blocks go through a `Decompressor`
the caller gives (`okay.compress`, being written, will give one); without one a zlib block is the error
`NoDecompressor`, "zlib blobs need okay.compress (not yet in the library)". lzma, bzip2, lz4 and zstd blocks are
`Unsupported`. Input is untrusted: every length, index and count is checked, so no file makes the reader panic or read
outside its bytes.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Open`, `FromBytes` | `function Open(string_view path) -> Reader throws Error`, `function FromBytes(string_view bytes) -> Reader throws Error` | a reader of a file (read through `okay.io.Reader`) or of bytes in memory (they must stay while it is used); the header block is read and checked first | `Error.Io`, and the errors below |
| `OpenWith`, `FromBytesWith` | `function OpenWith(string_view path, own Decompressor d) -> Reader throws Error` | the same with a Decompressor (needed when the header block is compressed too) | |
| `Decompressor` | `interface Decompressor { function Zlib(this, string_view data, unsigned long rawSize, ref string out) -> bool }` | turns a zlib stream into its bytes (appended to `out`); false for bad data | |
| `Reader.header` | `Header { hasBBox, left, right, top, bottom, required, optional, writingProgram, source, replicationTimestamp, replicationSequence, replicationBaseUrl }` | the OSMHeader block (bbox in nanodegrees) | |
| `Reader.Next` | `function Next(ref this) -> bool throws Error` | the next element into `r.element`; false at the end | the errors below |
| `Reader.SetDecompressor`, `BlobOffset` | `function SetDecompressor(ref this, own Decompressor d)`, `function BlobOffset(this) -> unsigned long` | the Decompressor for the next blocks; the file offset of the block being read | |
| `Element` | `kind` (`Kind.Node`, `Way`, `Relation`), `id`, `latNano`, `lonNano` (exact), `lat`, `lon` (degrees), `tags` (`List<Tag>`), `refs`, `refLatNano`, `refLonNano` (ways; the places only with "LocationsOnWays"), `members` (`List<Member>`), `info`; `Get(key) -> string_view?` | one element | |
| `Tag`, `Member`, `MemberType`, `Info` | `Tag { key, value }`, `Member { type, id, role }`, `MemberType { Node, Way, Relation }`, `Info { present, version, timestamp, changeset, uid, user, visible }` | parts of an element (`timestamp` in ms; `version` -1 and `visible` true when not given) | |
| `Writer` | `Writer(long granularity = 100, long latOffset = 0, long lonOffset = 0, unsigned long perBlock = 8000)`; `AddOptionalFeature`, `WriteHeader(program)`, `AddNode(id, latNano, lonNano, Tag[] tags)`, `AddWay(id, long[] refs, Tag[] tags)`, `AddRelation(id, Member[] members, Tag[] tags)`, `Flush()`, `AsStr()`, `Clear()` | writes a file of raw blocks: nodes as DenseNodes, a block every `perBlock` elements and at `Flush`; in a block nodes come first, then ways, then relations; coordinates rounded to the grid (half away from zero); no Info | a granularity or block size below 1 panics |
| `AppendBlob`, `AppendZlibBlob` | `function AppendBlob(ref string out, string_view type, string_view block)` | one framed block of raw or zlib data (made elsewhere) | |
| `Error`, `ErrorKind`, `Describe` | `enum Error { Io(from os.IoError e), Wire(from protobuf.ReadError e), Invalid(ErrorKind kind, unsigned long blob, string detail) }` | `Invalid` gives the file offset of the block at fault; `Wire` offsets count from the start of the block's bytes. Kinds: `Truncated`, `HeaderTooBig`, `BlobTooBig`, `BadBlob`, `OutOfOrder` (no header first, or a second one), `UnknownFeature`, `NoDecompressor`, `Unsupported`, `DecompressFailed`, `BadStringIndex`, `KeysValsMismatch`, `BadDenseTags` (no 0 after a node's tags, a key with no value, data after the last node), `LengthMismatch`, `BadMemberType`, `MissingField` | |

```okayscript run
import okay.osm

var w = osm.Writer()
w.WriteHeader("example")
osm.Tag[1] tags = [osm.Tag { key = "name", value = "Café" }]
w.AddNode(1, 51500700000, -124600000, tags)
w.AddNode(2, 51500800000, -124500000, tags[0..0])
long[2] refs = [1, 2]
w.AddWay(10, refs, tags)
w.Flush()
try {
    var r = try osm.FromBytes(w.AsStr())
    print(r.header.writingProgram, r.header.required)
    while (try r.Next()) {
        ref var e = r.element
        match (e.kind) {
            Node => print($"node {e.id} {e.lat:.7} {e.lon:.7} {e.Get("name") ?? "-"}")
            Way => print("way", e.id, e.refs, e.Get("name") ?? "-")
            Relation => print("relation", e.id)
        }
    }
    string zfile = string()
    osm.AppendBlob(ref zfile, "OSMHeader", "")
    osm.AppendZlibBlob(ref zfile, "OSMData", "x", 10)
    var z = try osm.FromBytes(zfile.AsStr())
    try z.Next()
} catch (osm.Error e) {
    print(osm.Describe(e))
}
```

```output
example [OsmSchema-V0.6, DenseNodes]
node 1 51.5007000 -0.1246000 Café
node 2 51.5008000 -0.1245000 -
way 10 [1, 2] Café
osm: block at byte 19: zlib blobs need okay.compress (not yet in the library): give the reader a Decompressor
```

Tests: `run/osm_read` (Writer files with dense nodes, negative and extreme coordinates, UTF-8 tags, an empty value,
ways, relations with all three member types; a granularity of 1000 with offsets and rounding; a hand-made file with a
bbox, replication fields, plain nodes with Info, DenseInfo, a way with node places, an unknown block type and skipped
fields), `run/osm_stream` (1250 elements in 179 blocks streamed from a file; 12000 nodes in zlib blocks through a test
stand-in Decompressor that takes only stored deflate blocks, and its bad Adler-32, wrong size and missing-Decompressor
errors), `run/osm_errors` (every framing, order and block mistake with its error, and 3000 randomly changed files read
without a crash).

## okay.db and its drivers (databases)

Files: `okayscript/okay/db.okay` and `okayscript/okay/db/` (`sqlite.okay`, `sqlite/file.okay`, `sqlite/parse.okay`,
`postgres.okay`, `redis.okay`). **Implemented** (native compiler; all three targets, Windows through stand-ins). One
database interface (`okay.db`: connections, `?` parameters sent apart from the SQL text, prepared statements,
transactions and savepoints, rows into structs, a query builder, migrations, a pool) with drivers for SQLite (our own
file format and SQL engine), PostgreSQL (protocol 3.0) and Redis (RESP2/RESP3). Every name, example and limit is on
[Databases](Databases).

## okay.unicode

File: `okayscript/okay/unicode.okay`; `import okay.unicode`. **Implemented** (2026-12-12) on all three targets
(linux-x64; ARM64 simulator; Windows stand-ins). Unicode encodings: UTF-16 and UTF-32 as bytes in either byte order,
byte-order marks, Latin-1 (ISO 8859-1), repairing broken UTF-8, and the slice helpers (walking code points forwards and
backwards, cutting on a boundary, a character's width on a grid of cells). The slice helpers moved here from the engine
port `engine.core.utf8` (that module keeps only its C interface on top of this one, and `utf8_compare` still checks every
function against the engine's C++). Decoding never fails: a broken piece becomes U+FFFD, as `foreach` over a
`string_view` reads it; `IsValid` (or okay.text's `IsValidUtf8`) tells beforehand. Encoded bytes are held in a `string`
(it holds any bytes). Character categories and case are in [okay.unicode.chars](#okayunicodechars), normalization in
[okay.unicode.normal](#okayunicodenormal): they carry the Unicode data tables, so a program that only needs the encodings
imports this module and stays small. The script VM does not have this module.

| Name | Signature | What it does |
|---|---|---|
| `EncodeUtf16` | `function EncodeUtf16(string_view s, bool bigEndian = false, bool mark = false) -> string` | the UTF-16 bytes of the text (RFC 2781), little-endian unless `bigEndian`, the byte-order mark first when `mark` |
| `DecodeUtf16` | `function DecodeUtf16(string_view bytes, bool bigEndian = false) -> string` | UTF-16 bytes back to UTF-8 text; a surrogate without its partner and an odd last byte are U+FFFD each |
| `EncodeUtf32`, `DecodeUtf32` | the same shapes | UTF-32 (one 4-byte unit a code point); a unit that is not a Unicode scalar, and 1 to 3 bytes left over, are U+FFFD |
| `Encoding` | `public enum Encoding { Utf8, Utf16Little, Utf16Big, Utf32Little, Utf32Big }` | what a byte-order mark names |
| `DetectMark` | `function DetectMark(string_view bytes, ref unsigned long markLength) -> Encoding` | the encoding the byte-order mark at the start names and the mark's length (0 and `Utf8` when there is none) |
| `DecodeText` | `function DecodeText(string_view bytes) -> string` | bytes from a file or the network as UTF-8 text: the mark picks the encoding and is removed; without one, UTF-8 (repaired) |
| `Repair` | `function Repair(string_view s) -> string` | the text with each broken UTF-8 piece replaced by one U+FFFD |
| `FromLatin1` | `function FromLatin1(string_view bytes) -> string` | ISO 8859-1 bytes as UTF-8 (byte b is U+0000 + b) |
| `ToLatin1` | `function ToLatin1(string_view s, ref string out) -> bool` | the Latin-1 bytes of the text; `false` (and `out` unchanged) for a character above U+00FF or broken UTF-8 |
| `Next`, `Prev` | `function Next(unsigned char[] p, ref unsigned long i) -> unsigned int` | the code point at byte `i` (or before it) and `i` moved past it; broken bytes are U+FFFD and move at least one byte |
| `NextChecked` | `function NextChecked(unsigned char[] p, ref unsigned long i, ref bool valid) -> unsigned int` | `Next`, and whether the bytes were well formed |
| `Length`, `Offset` | `function Length(unsigned char[] p) -> unsigned long`; `Offset(p, k)` | how many code points; the byte where code point `k` starts |
| `IsValid`, `IsAscii` | `function IsValid(unsigned char[] p) -> bool` | whole UTF-8; only bytes below 128 |
| `Sanitize` | `function Sanitize(unsigned char[] p, unsigned char[] out) -> unsigned long` | `Repair` into a buffer (room for 3 bytes a byte) |
| `Substr`, `Truncate`, `TruncateBytes` | `function TruncateBytes(unsigned char[] p, unsigned long maxBytes) -> unsigned long` | cutting by code points, or to at most `maxBytes` without cutting a character in half |
| `CellWidth` | `function CellWidth(unsigned int cp) -> int` | 0 for combining marks and invisible format characters, 2 for wide East Asian characters and emoji, 1 otherwise (the engine's ranges from UAX #11) |
| `ToUtf16`, `FromUtf16`, `ToUtf32`, `FromUtf32` | `function ToUtf16(unsigned char[] p, unsigned short[] out) -> unsigned long` | the same conversions as code units in buffers the caller gives |
| `REPLACEMENT` | `public const unsigned int` | 65533 (U+FFFD) |

```okayscript run
import okay.unicode

string bytes = unicode.EncodeUtf16("Aé€", true, true)
print(HexEncode(bytes.AsStr()))
print(unicode.DecodeText(bytes.AsStr()))
string latin = string()
print($"{unicode.ToLatin1("café", ref latin)} {HexEncode(latin.AsStr())}")
print(unicode.FromLatin1(latin.AsStr()))
```

```output
feff004100e920ac
Aé€
true 636166e9
café
```

## okay.unicode.chars

File: `okayscript/okay/unicode/chars.okay`; `import okay.unicode.chars`. **Implemented** (2026-12-12) on all three
targets (linux-x64; ARM64 simulator; Windows stand-ins). Unicode characters: the general category of every code point
(UAX #44) and plain questions built on it, and case (the Unicode Standard 3.13): upper, lower and title case of whole
texts with the full mappings (ß to SS, ŉ to ʼN, ligatures such as ﬁ to FI, Greek with iota subscript), the final-sigma
rule (Σ at the end of a word becomes ς), the Turkish and Azeri rules (i and İ, ı and I) and the Lithuanian ones (the dot
over i and j) when the language is given, one-character mappings, and full case folding for comparing texts without
regard to case. The data are the Unicode Character Database 18.0.0 (`UNICODE_VERSION`), made into compact tables in
`okayscript/okay/unicode/chartables.okay` by `scripts/gen_unicode_tables.py` (Unicode License v3,
`okayscript/okay/unicode/LICENSE-Unicode.txt`: a program that imports this module carries the tables, so ship that
notice with it). okay.text's `IsLetter`, `IsDigit`, `ToUpper` and the like stay ASCII only (fast, always loaded); these
are the Unicode ones. Text is UTF-8; a broken piece reads as U+FFFD and is written as it. A program that imports this
module grows by about 115 KB (`--release`, linux-x64; about 40 KB of it the tables). The script VM does not have this
module.

| Name | Signature | What it does |
|---|---|---|
| `Category` | `public enum Category { UppercaseLetter, LowercaseLetter, ..., Unassigned }` | the 30 general categories in UAX #44's order (Lu, Ll, Lt, Lm, Lo, Mn, Mc, Me, Nd, Nl, No, Pc, Pd, Ps, Pe, Pi, Pf, Po, Sm, Sc, Sk, So, Zs, Zl, Zp, Cc, Cf, Cs, Co, Cn) |
| `CategoryOf` | `function CategoryOf(char c) -> Category` | the general category of a character |
| `CategoryOfCode` | `function CategoryOfCode(unsigned int cp) -> Category` | the same for a number (a surrogate is `Surrogate`; above U+10FFFF `Unassigned`) |
| `CategoryCode` | `function CategoryCode(Category c) -> string_view` | the two-letter short name ("Lu", "Nd") |
| `IsLetter`, `IsDigit`, `IsNumber`, `IsLetterOrNumber` | `function IsLetter(char c) -> bool` | L*; Nd (a decimal digit of any script); Nd, Nl or No; letter or number |
| `IsUpperCase`, `IsLowerCase`, `IsTitleCase`, `IsCased` | `function IsUpperCase(char c) -> bool` | the Uppercase and Lowercase properties (so Ⓐ is upper case and ª lower case); Lt; the Cased property |
| `IsMark`, `IsPunctuation`, `IsSymbol`, `IsSeparator`, `IsControl` | `function IsMark(char c) -> bool` | M*; P*; S*; Z*; Cc |
| `IsWhitespace` | `function IsWhitespace(char c) -> bool` | the White_Space property (tab, line feed, space, U+00A0, U+3000, U+2028...; not U+200B) |
| `IsAssigned` | `function IsAssigned(char c) -> bool` | any category but Cn (noncharacters such as U+FFFF are not) |
| `CombiningClass` | `function CombiningClass(char c) -> int` | the canonical combining class, 0 to 254 (230 above, 220 below) |
| `UpperOf`, `LowerOf`, `TitleOf`, `FoldOf` | `function UpperOf(char c) -> char` | the simple one-character mappings and simple folding ('ß' stays 'ß'; 'ǆ' title is 'ǅ'; 'ς' folds to 'σ') |
| `ToUpper`, `ToLower` | `function ToUpper(string_view s, string_view language = "") -> string` | the text with the full mappings; `language` "tr", "az" or "lt" (also "tr-TR", "lt_LT") adds that language's rules |
| `ToTitle` | `function ToTitle(string_view s, string_view language = "") -> string` | each word's first cased character in title case, the rest in lower case; a word is a run of letters, marks, numbers, connector punctuation and case-ignorable characters (so "don't" is one word): a simple rule, not UAX #29's word boundaries |
| `FoldCase` | `function FoldCase(string_view s, string_view language = "") -> string` | full case folding (CaseFolding.txt C and F; with "tr" or "az" also T): for comparing and searching, not for showing |
| `EqualsIgnoringCase` | `function EqualsIgnoringCase(string_view a, string_view b, string_view language = "") -> bool` | equal full foldings (the standard's default caseless match, D144): "Fuß" equals "FUSS" |
| `UNICODE_VERSION` | `public const string_view` | "18.0.0" |

```okayscript run
import okay.unicode.chars

print(chars.ToUpper("Straße"))
print(chars.ToLower("ΌΣΟΣ"))
print(chars.ToTitle("hello wORLD"))
print(chars.ToUpper("istanbul", "tr"))
print(chars.EqualsIgnoringCase("Fuß", "FUSS"))
print(chars.CategoryCode(chars.CategoryOf('€')))
print(chars.IsLetter('ж') && chars.IsDigit('٣') && chars.IsWhitespace('\u{3000}'))
print(chars.CombiningClass('\u{301}'))
```

```output
STRASSE
όσος
Hello World
İSTANBUL
true
Sc
true
230
```

Tests: `okayscript/native/tests/run/unicode_case.okay` (one character of each of the 30 categories, the predicates, the
simple and full mappings, final sigma, the Turkish and Lithuanian rules, folding and comparing, broken UTF-8, all worked
out by hand from the UCD files; then, for every code point, that folding is stable and that folding removes every
difference the upper, lower and title case mappings make: true for all but U+0131, ı, whose upper case I folds to i
unless the Turkic folding is used).

## okay.unicode.normal

File: `okayscript/okay/unicode/normal.okay`; `import okay.unicode.normal`. **Implemented** (2026-12-12) on all three
targets (linux-x64; ARM64 simulator; Windows stand-ins). Unicode normalization (UAX #15): the four forms NFD, NFC, NFKD
and NFKC (full decomposition, canonical ordering by combining class, canonical composition with the composition
exclusions, Hangul syllables by the arithmetic of the standard's section 3.12), a check whether a text is already in a
form, and comparing texts by canonical equivalence. The decomposition and composition tables are in
`okayscript/okay/unicode/normaltables.okay` (UCD 18.0.0, made by `scripts/gen_unicode_tables.py`, Unicode License v3). A
program that imports this module grows by about 190 KB (`--release`, linux-x64: it imports okay.unicode.chars too;
the normalization tables are about 83 KB). Text that is already in the form (ASCII, and most text with no combining
marks) is found so in one pass and copied. Broken UTF-8 reads as U+FFFD, so such a text is never "normalized". The
script VM does not have this module.

| Name | Signature | What it does |
|---|---|---|
| `Form` | `public enum Form { Nfd, Nfc, Nfkd, Nfkc }` | a normalization form |
| `Normalize` | `function Normalize(string_view s, Form form) -> string` | the text in that form |
| `Nfc`, `Nfd`, `Nfkc`, `Nfkd` | `function Nfc(string_view s) -> string` | the same, one function a form |
| `IsNormalized` | `function IsNormalized(string_view s, Form form) -> bool` | whether the text is already in the form |
| `EqualsCanonical` | `function EqualsCanonical(string_view a, string_view b) -> bool` | canonically equivalent (equal NFD): "é" as one character equals "e" + U+0301; "ﬁ" does not equal "fi" (compare their NFKC for that) |
| `EqualsIgnoringCaseCanonical` | `function EqualsIgnoringCaseCanonical(string_view a, string_view b) -> bool` | the standard's canonical caseless match (D145): case and composition both ignored |

```okayscript run
import okay.unicode.normal

string composed = normal.Nfc("e\u{301}")
print(composed == "\u{E9}")
print(normal.Nfd("\u{E9}").Length())
print(normal.Nfkc("ﬁ ①"))
print(normal.EqualsCanonical("\u{E9}", "e\u{301}"))
print(normal.IsNormalized("e\u{301}", normal.Form.Nfc))
print(normal.EqualsIgnoringCaseCanonical("\u{C9}COLE", "e\u{301}cole"))
```

```output
true
3
fi 1
true
false
true
```

Tests: `okayscript/native/tests/run/unicode_normalization/` against the official NormalizationTest.txt of UCD 18.0.0:
every line of its parts 0, 3, 4 and 5, every 8th line of part 2 and every 16th of part 1 (2,337 lines, chosen by a fixed
rule in the generator, which writes them to `normdata.okay`; the whole file is 2.9 MB), each with all of the file's
invariants (c2 == NFC(c1) == NFC(c2) == NFC(c3) and the others) and `IsNormalized`; and every code point that is not in
part 1 must be the same in all four forms, checked for all 1,094,910 of them (on the ARM64 simulator every 64th block,
for its step limit).

## okay.pdf

File: `okayscript/okay/pdf.okay`; `import okay.pdf`. **Implemented** (design note 120's section 10) on all three
targets: a PDF writer. A `Document` is built in memory, page by page, and `Bytes()` gives the whole file: the
`%PDF-1.7` header, the objects, a cross-reference table with the exact byte offset of every object, and the trailer
(ISO 32000-1:2008 section 7.5). Coordinates are points (1/72 inch) from the page's bottom-left corner, y going up.
Text uses the 14 standard Type 1 fonts every PDF reader has (no font is embedded) with WinAnsiEncoding: Latin-1
characters (U+0020 to U+007E, U+00A0 to U+00FF) are written, any other becomes `?` and is counted. Streams are written
uncompressed, or compressed (`/Filter /FlateDecode`, zlib from okay.compress) when the field `compress` is `true`
(2026-12-12, `run/pdf_flate`). Drawing before the first `AddPage` is a mistake in the program (a
panic), and so is a page outside 3 to 14400 points.

| Name | Signature | What it does |
|---|---|---|
| `Document` | `struct`; fields `title`, `author`, `subject`, `keywords`, `creator`, `producer` (`string`) | a document being made; the fields go into the document information dictionary (ASCII as is, other text in UTF-16BE) |
| `compress` | `public bool compress = false` (a field of `Document`) | `true`: every content and image stream is written with FlateDecode (ISO 32000-1 7.4.4) |
| `SetCreated` | `function SetCreated(ref this, time.DateTime t)` | the creation date (`D:20231114221320Z`) |
| `AddPage`, `PageCount` | `function AddPage(ref this, double width = A4_WIDTH, double height = A4_HEIGHT)` | a page; the drawing calls after it draw on it |
| `SetFont` | `function SetFont(ref this, Font f, double size)` | the font and size of the text after it (Helvetica 12 to start) |
| `Text` | `function Text(ref this, double x, double y, string_view s) -> unsigned long` | text at (x, y), its baseline's start, in the fill colour; how many characters the font's encoding has not |
| `TextLines` | `function TextLines(ref this, double x, double y, List<string> lines, double leading, ref unsigned long missing) -> double` | lines `leading` points apart, down from y; the y below the last |
| `SetFillColor`, `SetStrokeColor` | `function SetFillColor(ref this, double r, double g, double b)` | RGB, each 0 to 1 (clamped) |
| `SetLineWidth` | `function SetLineWidth(ref this, double w)` | the width of stroked lines |
| `Line`, `Rect` | `function Rect(ref this, double x, double y, double w, double h, bool fill = false, bool stroke = true)` | a stroked line; a rectangle filled, stroked or both |
| `MoveTo`, `LineTo`, `CurveTo`, `ClosePath` | `function CurveTo(ref this, double x1, double y1, double x2, double y2, double x3, double y3)` | a path (CurveTo: a cubic Bezier curve) |
| `Stroke`, `Fill`, `FillStroke` | `function Fill(ref this)` | paint the path and end it (fill: the nonzero winding rule) |
| `AddImage` | `function AddImage(ref this, long width, long height, string_view samples, bool rgb = true) -> long` | an image of 8-bit samples, rows from the top (3 bytes a pixel, or 1 for gray); its number, or -1 when the size or the sample count is wrong |
| `DrawImage` | `function DrawImage(ref this, long id, double x, double y, double w, double h) -> bool` | draw it into a rectangle; `false` for no such image |
| `Bytes` | `function Bytes(this) -> string` | the whole PDF file |
| `Font` | `enum`: `Helvetica`, `HelveticaBold`, `HelveticaOblique`, `HelveticaBoldOblique`, `TimesRoman`, `TimesBold`, `TimesItalic`, `TimesBoldItalic`, `Courier`, `CourierBold`, `CourierOblique`, `CourierBoldOblique`, `Symbol`, `ZapfDingbats` | the 14 standard fonts; Symbol and ZapfDingbats keep their own encodings (codes 32 to 255 pass through) |
| `FontName`, `IsCourier` | `function FontName(Font f) -> string_view` | the PostScript name (`Times-Bold`); is it a Courier font |
| `Wrap` | `function Wrap(string_view text, double width, double size, double charWidth) -> List<string>` | lines no wider than `width` points, every character `charWidth` thousandths of the size wide: exact for Courier (`COURIER_WIDTH`, 600), an average the caller chooses for the other fonts; breaks at spaces and line breaks, inside a word only when it alone is too wide |
| `TextWidth` | `function TextWidth(string_view text, double size, double charWidth) -> double` | the width by the same measure |
| `CharWidth` | `function CharWidth(Font f, char c) -> double` | a character's advance width in thousandths of the size, from Adobe's Core14 metrics, as `Text` writes it (a character the font's encoding lacks: the width of the `?` written instead) |
| `MeasureText` | `function MeasureText(Font f, double size, string_view text) -> double` | the width in points of `text` in `f` at `size` (no kerning: `Text` writes none) |
| `WrapText` | `function WrapText(string_view text, double width, Font f, double size) -> List<string>` | `Wrap` with each character's real width in `f` |
| `A4_WIDTH`, `A4_HEIGHT`, `LETTER_WIDTH`, `LETTER_HEIGHT`, `COURIER_WIDTH` | `public const double` | 595.276 x 841.89 and 612 x 792 points; 600 |
| `AppendNumber`, `AppendLiteral`, `WinAnsi`, `DateText` | `function AppendLiteral(ref string o, string_view bytes)` | the pieces: a real number without exponent (up to 4 decimals), a literal string's escapes (`\(`, `\)`, `\\`, other bytes as `\ddd`), text as WinAnsi bytes, a PDF date |

Text widths (2026-12-12, **Implemented**, three targets, `run/pdf_widths`): `CharWidth`, `MeasureText` and
`WrapText` use the real widths of the 14 standard fonts, from Adobe's Core14 AFM files (third-party data the owner
allowed on 2026-12-12; kept unchanged with Adobe's licence in `third_party/adobe-core14-afm/`, turned into
`okay.pdf.widths` by `scripts/gen_pdf_font_widths.py`).

```okayscript run
import okay.pdf

print(pdf.MeasureText(pdf.Font.Helvetica, 10.0, "Hello"))
print(pdf.MeasureText(pdf.Font.TimesRoman, 10.0, "Hello"))
print(pdf.WrapText("Hello Hello Hello", 50.0, pdf.Font.Helvetica, 10.0).Join("|"))
```

```output
22.78
22.22
Hello Hello|Hello
```

```okayscript run
import okay.pdf
pdf.Document d = pdf.Document()
d.title = string("Hello")
d.AddPage(pdf.LETTER_WIDTH, pdf.LETTER_HEIGHT)
d.SetFont(pdf.Font.TimesBold, 14)
print(d.Text(72, 720, "Café (1)"))
d.SetLineWidth(0.5)
d.Line(72, 710, 300, 710)
foreach (line in pdf.Wrap("one two three four five six", 60, 10, pdf.COURIER_WIDTH)) {
    print(line.AsStr())
}
string file = d.Bytes()
print(file.AsStr().StartsWith("%PDF-1.7"))
print(file.AsStr().Find("(Caf\\351 \\(1\\)) Tj") > 0)
print(file.AsStr().EndsWith("%%EOF\n"))
```

```output
0
one two
three four
five six
true
true
true
```

## okay.mime

File: `okayscript/okay/mime.okay`; `import okay.mime`. **Implemented** (design note 120's section 10) on all three
targets: e-mail messages made and read. Making (RFC 5322, RFC 2045, 2046, 2047, 2183, 2231): Date (RFC 5322 3.3 in
UTC), From, To, Cc, Subject, Message-ID (made when none is given), MIME-Version and extra fields, folded to 78
characters where white space allows; CR and LF inside a value become spaces, so a value cannot add a field; a Subject
or extra field outside ASCII as encoded words; the body as text, HTML, or both as multipart/alternative, inside
multipart/mixed with attachments; text in 7bit when it is ASCII with short lines, else quoted-printable; attachments in
base64 (okay.base64), 76 characters a line; Bcc is not written. Reading: fields unfolded, multipart bodies of any kind
split at their boundaries (nested up to 16 deep), every leaf part's type, charset, file name and disposition, and its
body decoded from quoted-printable or base64. Field values are kept in okay.http's `Headers` (names compared without
case).

| Name | Signature | What it does |
|---|---|---|
| `Message` | `struct`; fields `from` (`string`), `to`, `cc`, `bcc` (`List<string>`), `subject`, `text`, `html`, `messageId` (`string`), `extra` (`http.Headers`) | a message to make; mailboxes as `Mailbox` writes them |
| `SetDate` | `function SetDate(ref this, time.DateTime t)` | the Date field (the time now when not set) |
| `Attach` | `function Attach(ref this, string_view name, string_view contentType, string_view data)` | a file (an empty type is application/octet-stream) |
| `Recipients` | `function Recipients(this) -> List<string>` | the bare addresses of To, Cc and Bcc, for SMTP |
| `Build` | `function Build(this) -> string` | the message, every line ending in CRLF |
| `Parse` | `function Parse(string_view text) -> ParsedMessage throws MimeError` | read a message (CRLF or LF line ends) |
| `ParsedMessage` | `struct`; `headers` (`http.Headers`), `parts` (`List<Part>`); `FieldText(name)`, `Text()`, `Html()` | a field with encoded words decoded; the first plain or HTML part that is not an attachment |
| `Part` | `struct`; `headers`, `type` (small letters, text/plain when none), `charset`, `fileName`, `attachment`, `body` (decoded) | one leaf part; an unknown transfer encoding leaves the body as it came and the type application/octet-stream (RFC 2049) |
| `MimeError`, `ErrorText` | `enum MimeError { Bad(string_view why) }` | a field line without a colon or with a bad name, a folded line first, a multipart without a boundary or a delimiter, parts too deep |
| `Mailbox` | `function Mailbox(string_view name, string_view address) -> string` | `Ann Lee <ann@x.org>`, a quoted name when it has special characters, encoded words outside ASCII |
| `AddressOf`, `SplitAddresses` | `function SplitAddresses(string_view list) -> List<string>` | the address between `<` `>`; a list split at commas outside quotes and brackets |
| `QpEncode`, `QpDecode` | `function QpEncode(string_view s) -> string` | quoted-printable (RFC 2045 6.7): lines of at most 76 characters with soft breaks, CRLF line ends |
| `EncodeWords`, `DecodeWords` | `function EncodeWords(string_view s, unsigned long first = 0) -> string` | RFC 2047 `=?UTF-8?B?...?=` words of at most 75 characters; decoding knows UTF-8, US-ASCII and ISO-8859-1 |
| `DateField`, `MakeMessageId`, `Latin1ToUtf8` | `function DateField(time.DateTime t) -> string` | `Tue, 14 Nov 2023 22:13:20 +0000`; `<...@domain>`; ISO-8859-1 bytes as UTF-8 |

Not there: dates read back from text, RFC 2231 parameter continuations (`name*0=`), message/rfc822 parts read as
messages, S/MIME and PGP, charsets other than UTF-8, US-ASCII and ISO-8859-1.

```okayscript run
import okay.mime
import okay.time
mime.Message m = mime.Message()
m.from = mime.Mailbox("Ann Lee", "ann@example.com")
m.to.Push(mime.Mailbox("Zoë", "zoe@example.org"))
m.subject = string("Café")
m.SetDate(time.FromUnix(1700000000))
m.messageId = string("1@example.com")
m.text = string("Hi Zoë\n")
string wire = m.Build()
print(wire.AsStr().Replace("\r\n", "\n").AsStr())
mime.ParsedMessage p = mime.Parse(wire.AsStr()) catch mime.ParsedMessage()
print(p.FieldText("Subject").AsStr())
print(p.Text().AsStr().Replace("\r\n", "").AsStr())
print(mime.QpDecode("a=3Db =\r\nc").AsStr())
```

```output
Date: Tue, 14 Nov 2023 22:13:20 +0000
From: Ann Lee <ann@example.com>
To: =?UTF-8?B?Wm/Dqw==?= <zoe@example.org>
Subject: =?UTF-8?B?Q2Fmw6k=?=
Message-ID: <1@example.com>
MIME-Version: 1.0
Content-Type: text/plain; charset=utf-8
Content-Transfer-Encoding: quoted-printable

Hi Zo=C3=AB

Café
Hi Zoë
a=b c
```

## okay.smtp

File: `okayscript/okay/smtp.okay`; `import okay.smtp`. **Experimental** (design note 120's section 10): an SMTP
client (RFC 5321) on okay.net's TCP, tested on linux-x64 and the Windows stand-ins against a scripted server on
127.0.0.1, not yet against a real mail server or on Windows itself. The greeting, EHLO (HELO when EHLO is refused) and
the extensions; MAIL FROM, RCPT TO (the transaction goes on when one recipient is accepted; refused ones are in
`refused`; when all are refused it sends RSET and throws), DATA with CRLF line ends and dot-stuffing (RFC 5321 4.5.2),
QUIT; replies of one or many lines with their code checked; a timeout on every read and write; BODY=8BITMIME for 8-bit
bodies when offered. AUTH (RFC 4954) with PLAIN (RFC 4616) or LOGIN. **Encryption** (2026-12-12, **Implemented** on
Linux, `tests/tls/smtp_starttls` against real TLS; on Windows it goes through okay.tls's SChannel and compiles, but has
not been run there yet) is in its own module, `okay.smtps` (`import okay.smtps`), as
okay.https is, so a program that sends mail without TLS does not load the TLS library: `smtps.StartTls` upgrades the connection with STARTTLS (RFC 3207: then
EHLO again, the earlier extensions forgotten; bytes the server sends between its 220 and the handshake are refused),
`smtps.OpenTls` uses TLS from the first byte (port 465, RFC 8314), both through [okay.tls](#okaytls) with the server's
certificate always verified. `Login` refuses to send a password over a connection that is not encrypted
(`NeedsEncryption`) unless the program sets `allowPlainAuth` (for a server on the same machine or a test).

| Name | Signature | What it does |
|---|---|---|
| `Client` | `struct`; `lastCode`, `lastText`, `extensions`, `refused`, `allowPlainAuth` | one connection; the last reply's code and text |
| `Open` | `function Open(ref this, string_view host, unsigned short port, string_view helloName, long ms) throws SmtpError` | connect, read the greeting, EHLO (or HELO); `ms` the timeout of each step |
| `Start` | `function Start(ref this, own net.TcpStream s, string_view helloName, long ms) throws SmtpError` | the same on a connection made by the caller |
| `HasExtension`, `OffersAuth`, `OffersStartTls` | `function OffersAuth(this, string_view mechanism) -> bool` | what the EHLO reply listed (without case) |
| `smtps.StartTls` | `function StartTls(ref smtp.Client c, string_view host, tls.ClientConfig cfg = tls.ClientConfig()) throws SmtpError` | STARTTLS, the handshake (certificate verified for `host` against `cfg`'s CAs, the system's by default), EHLO again; `NoStartTls` when not offered or already encrypted; a refused certificate is `Net(Tls)` (`tls.LastError()` says why) |
| `smtps.OpenTls` | `function OpenTls(ref smtp.Client c, string_view host, unsigned short port, string_view helloName, long ms, tls.ClientConfig cfg = tls.ClientConfig()) throws SmtpError` | `Open` with TLS from the first byte (465) |
| `IsEncrypted` | `function IsEncrypted(this) -> bool` | after `smtps.StartTls` or `smtps.OpenTls` |
| `Login` | `function Login(ref this, string_view user, string_view password) throws SmtpError` | AUTH PLAIN, else AUTH LOGIN; `NeedsEncryption` on a connection that is not encrypted unless `allowPlainAuth` |
| `Send` | `function Send(ref this, string_view from, List<string> to, string_view data) -> unsigned long throws SmtpError` | one message to bare addresses; how many recipients were accepted |
| `SendMessage` | `function SendMessage(ref this, mime.Message m) -> unsigned long throws SmtpError` | an okay.mime Message to its Recipients(), from its From |
| `Reset`, `Quit`, `Close` | `function Quit(ref this) throws SmtpError` | RSET; QUIT and close; close without QUIT |
| `Command`, `ReadReply` | `function Command(ref this, string_view line) throws SmtpError` | one command and its reply, for extensions this client lacks |
| `Stuffed` | `function Stuffed(string_view data) -> string` | the DATA bytes: CRLF line ends, a `.` before each line starting with `.`, then `.` CRLF |
| `SmtpError`, `ErrorText` | `enum`: `Net(net.NetError e)`, `BadReply`, `Rejected(int code)`, `NeedsEncryption`, `NoMechanism`, `BadAddress`, `NotOpen`, `NoStartTls` | what went wrong; an address with CR, LF, `<` or `>` is refused before anything is sent |

Not there: pipelining, SIZE checks, SMTPUTF8, DSN, CHUNKING. Reading mail: [okay.pop3](#okaypop3) and
[okay.imap](#okayimap).

```okayscript run
import okay.smtp
print(smtp.Stuffed(".hidden\nline\n").AsStr().Replace("\r\n", "|").AsStr())
smtp.Client c = smtp.Client()
try {
    try c.Login("ann", "secret")
} catch (smtp.SmtpError e) {
    print(smtp.ErrorText(e).AsStr())
}
```

```output
..hidden|line|.|
not connected
```

## okay.sasl

File: `okayscript/okay/sasl.okay`; `import okay.sasl`. **Implemented** (2026-12-12): the parts of SASL (RFC 4422) the
mail clients share, so [okay.smtp](#okaysmtp), [okay.pop3](#okaypop3) and [okay.imap](#okayimap) have one copy. PLAIN
(RFC 4616 section 2): NUL, the user, NUL, the password, as Base64 (no authorization identity).

| Name | Signature | What it does |
|---|---|---|
| `PlainResponse` | `function PlainResponse(string_view user, string_view password) -> string` | the Base64 text of PLAIN's message |
| `PlainAllowed` | `function PlainAllowed(string_view user, string_view password) -> bool` | false when either has a NUL (RFC 4616 forbids it), CR or LF |

```okayscript run
import okay.sasl
print(sasl.PlainResponse("ann", "secret"))
print(sasl.PlainAllowed("ann", "a\0b"))
```

```output
AGFubgBzZWNyZXQ=
false
```

## okay.pop3

File: `okayscript/okay/pop3.okay`; `import okay.pop3`. **Experimental** (2026-12-12, branch `claude/okayscript-stdlib`): reading
mail with POP3 (RFC 1939), a client on okay.net's TCP, tested on linux-x64 and the Windows stand-ins against a scripted
server on 127.0.0.1 (`tests/run/pop3_client`) and on Linux over real TLS (`tests/tls/pop3_tls`), not yet against a real
mail server or on Windows itself. The greeting; replies `+OK` and `-ERR` with their text (`lastOk`, `lastText`);
multi-line replies ended by a line of one `.`, with the dot-stuffing taken off; CAPA (RFC 2449, asked for in `Open`; a
server without it leaves `capabilities` empty); STAT, LIST, UIDL (a unique-id is 1 to 70 characters 0x21 to 0x7E),
RETR, TOP, DELE, RSET, NOOP, QUIT (the messages marked deleted go only at QUIT). `Login` uses AUTH PLAIN with its
initial response (RFC 5034, through [okay.sasl](#okaysasl)) when CAPA lists `SASL PLAIN`, else USER and PASS. A
fetched message goes to [okay.mime](#okaymime) with `RetrieveMessage`. **Limits**: a status line (and a CAPA, LIST or
UIDL line) is at most 4096 bytes; a whole multi-line reply at most `maxResponse` bytes (64 MiB at the start; past it
`TooLarge`, and the connection is closed). A reply that is not POP3 is `BadReply` (and closes the connection when
what follows cannot be trusted to be in step); nothing a server sends makes the program panic. **Encryption** is in
its own module, `okay.pop3s` (`import okay.pop3s`), as okay.smtps is, so a program that reads mail without TLS does
not load the TLS library: `pop3s.Stls` upgrades the connection with STLS (RFC 2595 section 4: then CAPA again; bytes
the server sends between its `+OK` and the handshake are refused), `pop3s.OpenTls` uses TLS from the first byte (port
995, RFC 8314), both through [okay.tls](#okaytls) with the server's certificate always verified. `Login` refuses to
send a password over a connection that is not encrypted (`NeedsEncryption`) unless the program sets `allowPlainAuth`.

| Name | Signature | What it does |
|---|---|---|
| `Client` | `struct`; `lastOk`, `lastText`, `capabilities`, `allowPlainAuth`, `maxResponse` | one connection; the last reply |
| `Open` | `function Open(ref this, string_view host, unsigned short port, long ms) throws Pop3Error` | connect (110), read the greeting, CAPA; `ms` the timeout of each step |
| `Start` | `function Start(ref this, own net.TcpStream s, long ms) throws Pop3Error` | the same on a connection made by the caller |
| `Capabilities` | `function Capabilities(ref this) -> bool throws Pop3Error` | CAPA again; false when the server does not know it |
| `HasCapability`, `OffersSasl`, `OffersStls` | `function OffersSasl(this, string_view mechanism) -> bool` | what CAPA listed (without case) |
| `pop3s.Stls` | `function Stls(ref pop3.Client c, string_view host, tls.ClientConfig cfg = tls.ClientConfig()) throws Pop3Error` | STLS, the handshake (certificate verified for `host`), CAPA again; `NoStls` when not offered or already encrypted |
| `pop3s.OpenTls` | `function OpenTls(ref pop3.Client c, string_view host, unsigned short port, long ms, tls.ClientConfig cfg = tls.ClientConfig()) throws Pop3Error` | `Open` with TLS from the first byte (995) |
| `IsEncrypted`, `IsOpen` | `function IsEncrypted(this) -> bool` | |
| `Login` | `function Login(ref this, string_view user, string_view password) throws Pop3Error` | AUTH PLAIN, else USER and PASS; `NeedsEncryption` unencrypted unless `allowPlainAuth` |
| `Stat` | `function Stat(ref this) -> (unsigned long, unsigned long) throws Pop3Error` | how many messages and their bytes |
| `ListMessages` | `function ListMessages(ref this) -> List<Listing> throws Pop3Error` | LIST: each message's `number` and `size` |
| `Uidl` | `function Uidl(ref this) -> List<UidListing> throws Pop3Error` | each message's `number` and `uid` |
| `Retrieve` | `function Retrieve(ref this, unsigned long n) -> string throws Pop3Error` | RETR: the message, CRLF line ends, dot-stuffing taken off |
| `RetrieveMessage` | `function RetrieveMessage(ref this, unsigned long n) -> mime.ParsedMessage throws Pop3Error` | RETR read by `mime.Parse`; `BadMessage` when it cannot |
| `Top` | `function Top(ref this, unsigned long n, unsigned long bodyLines) -> string throws Pop3Error` | the header and the first lines of the body |
| `Delete`, `Reset`, `Noop`, `Quit`, `Close` | `function Quit(ref this) throws Pop3Error` | DELE, RSET, NOOP; QUIT and close (closed even on `-ERR`); close without QUIT |
| `Command`, `ReadData` | `function Command(ref this, string_view line) throws Pop3Error` | one command and its status line; a multi-line reply's lines, for commands this client lacks |
| `Pop3Error`, `ErrorText` | `enum`: `Net(net.NetError e)`, `BadReply`, `Rejected`, `TooLarge`, `NeedsEncryption`, `BadArgument`, `BadMessage`, `NotOpen`, `NoStls` | what went wrong; a command with CR, LF or NUL, or message number 0, is refused before anything is sent |

Not there: APOP (it needs MD5, and cryptography is never our own code), SASL mechanisms other than PLAIN, pipelining
(RFC 2449's PIPELINING), RESP-CODES read as codes (they stay in `lastText`).

```okayscript run
import okay.pop3
pop3.Client c = pop3.Client()
try {
    try c.Login("ann", "secret")
} catch (pop3.Pop3Error e) {
    print(pop3.ErrorText(e))
}
```

```output
not connected
```

## okay.imap

File: `okayscript/okay/imap.okay`; `import okay.imap`. **Experimental** (2026-12-12, branch `claude/okayscript-stdlib`): reading
mail with IMAP, a client on okay.net's TCP for IMAP4rev2 (RFC 9051) and IMAP4rev1 (RFC 3501) servers, tested on
linux-x64 and the Windows stand-ins against a scripted server on 127.0.0.1 (`tests/run/imap_client`) and on Linux over
real TLS (`tests/tls/imap_tls`), not yet against a real mail server or on Windows itself. Tagged commands (`A1`,
`A2`, ...) and the server's tagged, untagged and continuation responses; literals `{n}` in both directions (the client
waits for the server's `+` before each literal it sends, unless the server offers LITERAL+, RFC 7888: then `{n+}`);
responses read by a small tokenizer (atoms, quoted strings, literals, parenthesised lists, NIL), never by searching the
text. CAPABILITY (from the greeting, or asked), LOGIN, AUTHENTICATE PLAIN (with SASL-IR's initial response when
offered, RFC 4959), ENABLE UTF8=ACCEPT (RFC 6855), SELECT and EXAMINE, LIST, SEARCH and UID SEARCH (answered with SEARCH
or ESEARCH's ALL, RFC 4731), FETCH and UID FETCH of FLAGS, RFC822.SIZE, BODY.PEEK[] and BODY.PEEK[HEADER], STORE
(.SILENT), COPY, EXPUNGE, CLOSE, NOOP, LOGOUT. Mailbox names are sent and read in modified UTF-7 (RFC 3501 5.1.3,
`EncodeMailboxName`, `DecodeMailboxName`) unless UTF8=ACCEPT or IMAP4rev2 is enabled, when they are UTF-8. A string
goes as an atom, a quoted string or a literal, whichever can hold it. **Limits**: one response line is at most 65536
bytes; everything one command gets back (lines and literals) at most `maxResponse` bytes (64 MiB at the start); a
literal that would pass it is `TooLarge` before any of it is read, and the connection is closed; a search result has
at most 1000000 numbers. A response that is not IMAP is `BadReply` (and closes the connection when what follows
cannot be trusted to be in step); nothing a server sends makes the program panic. **Encryption** is in its own module,
`okay.imaps` (`import okay.imaps`): `imaps.StartTls` (RFC 9051 6.2.1: then CAPABILITY again; bytes the server sends
between its OK and the handshake are refused) and `imaps.OpenTls` (port 993, RFC 8314), through [okay.tls](#okaytls)
with the server's certificate always verified. `Login` refuses to send a password over a connection that is not
encrypted (`NeedsEncryption`) unless the program sets `allowPlainAuth`.

| Name | Signature | What it does |
|---|---|---|
| `Client` | `struct`; `lastStatus`, `lastText`, `lastCode`, `responses`, `capabilities`, `allowPlainAuth`, `preauth`, `utf8`, `exists`, `maxResponse` | one connection; the last tagged response and the untagged ones that came with it |
| `Open` | `function Open(ref this, string_view host, unsigned short port, long ms) throws ImapError` | connect (143), read the greeting (OK or PREAUTH; BYE is `Bye`), learn the capabilities |
| `Start` | `function Start(ref this, own net.TcpStream s, long ms) throws ImapError` | the same on a connection made by the caller |
| `imaps.StartTls` | `function StartTls(ref imap.Client c, string_view host, tls.ClientConfig cfg = tls.ClientConfig()) throws ImapError` | STARTTLS, the handshake, CAPABILITY again; `NoStartTls` when not offered or already encrypted |
| `imaps.OpenTls` | `function OpenTls(ref imap.Client c, string_view host, unsigned short port, long ms, tls.ClientConfig cfg = tls.ClientConfig()) throws ImapError` | `Open` with TLS from the first byte (993) |
| `HasCapability`, `Capability`, `EnableUtf8` | `function EnableUtf8(ref this) -> bool throws ImapError` | what the server offers; CAPABILITY anew; ENABLE UTF8=ACCEPT when offered (whether it is on) |
| `Login` | `function Login(ref this, string_view user, string_view password) throws ImapError` | AUTHENTICATE PLAIN when AUTH=PLAIN is offered, else LOGIN (`NoMechanism` with LOGINDISABLED); `NeedsEncryption` unencrypted unless `allowPlainAuth`; the capabilities learnt anew |
| `Select`, `Examine` | `function Select(ref this, string_view mailbox) -> MailboxInfo throws ImapError` | `exists`, `recent`, `uidValidity`, `uidNext`, `flags`, `permanentFlags`, `readOnly` |
| `ListMailboxes` | `function ListMailboxes(ref this, string_view reference, string_view pattern) -> List<MailboxEntry> throws ImapError` | LIST: each mailbox's `name` (UTF-8), `delimiter` (`""` for NIL), `attributes` |
| `Criteria` | `struct`: `.All()`, `.Unseen()`, `.From(text)`, `.Subject(text)`, `.Since(year, month, day)` | a search; every key must match |
| `Search` | `function Search(ref this, Criteria q, bool uid = false) -> List<unsigned long> throws ImapError` | SEARCH (UID SEARCH): the numbers (UIDs); `CHARSET UTF-8` for text outside ASCII |
| `Fetch` | `function Fetch(ref this, string_view set, int items, bool uid = false) -> List<FetchResult> throws ImapError` | FETCH (UID FETCH) of `imap.FLAGS`, `SIZE`, `BODY`, `HEADER` (or-ed) and the UID: `number`, `uid`, `flags`, `size`, `body`, `header` (with `hasFlags`, `hasBody`, `hasHeader`); items it does not ask for are skipped |
| `FetchMessage` | `function FetchMessage(ref this, unsigned long uid) -> mime.ParsedMessage throws ImapError` | a whole message by UID, read by `mime.Parse` |
| `Store` | `function Store(ref this, string_view set, int how, List<string> flags, bool uid = false) throws ImapError` | `imap.ADD`, `REMOVE` or `REPLACE` the flags (.SILENT) |
| `Copy`, `Expunge`, `CloseMailbox`, `Noop`, `Logout`, `Close` | `function Expunge(ref this) -> List<unsigned long> throws ImapError` | COPY; EXPUNGE (the numbers removed); CLOSE; NOOP (`exists` kept up to date); LOGOUT and close; close without LOGOUT |
| `EncodeMailboxName`, `DecodeMailboxName` | `function DecodeMailboxName(string_view encoded, ref string out) -> bool` | modified UTF-7 both ways; false for text that is not (a byte outside 0x20-0x7E, broken base64, a lone surrogate, a superfluous shift) |
| `Command`, `CommandLine`, `ReadResponse`, `Response`, `Token` | `function Command(ref this, CommandLine a) throws ImapError` | one command (`CommandLine("X").Raw(words)`, `.Text(string)`) and its responses as tokens, for commands this client lacks; NO and BAD are not thrown |
| `ImapError`, `ErrorText` | `enum`: `Net(net.NetError e)`, `BadReply`, `No`, `Bad`, `Bye`, `TooLarge`, `NeedsEncryption`, `NoMechanism`, `BadArgument`, `BadMessage`, `NotOpen`, `NoStartTls` | what went wrong; a bad sequence set, flag or date is refused before anything is sent |

Not there: IDLE, APPEND, MOVE, NAMESPACE, STATUS, BODYSTRUCTURE and ENVELOPE (skipped when a server sends them),
partial fetches, CONDSTORE, COMPRESS, SASL mechanisms other than PLAIN.

```okayscript run
import okay.imap
string e = imap.EncodeMailboxName("Entwürfe & co")
print(e)
string back = string("")
print(imap.DecodeMailboxName(e.AsStr(), ref back))
print(back)
print(imap.DecodeMailboxName("&Jjo!", ref back))
```

```output
Entw&APw-rfe &- co
true
Entwürfe & co
false
```

## okay.zone

File: `okayscript/okay/zone.okay`; `import okay.zone`. **Implemented** (design note 120) on linux-x64 and linux-arm64;
on Windows only POSIX rules work (below). Time zones and local time, read from **the operating system's own zone
files** at run time: TZif files (RFC 8536, versions 1, 2 and 3) and POSIX TZ rules (POSIX XBD 8.3). Nothing of a
time-zone database is bundled with OkayScript (CLAUDE.md rule 19a): the answers are those of the files the machine
has, and they change when the machine's files are updated. A module of its own so that programs which only need UTC
([okay.time](#okaytime)) carry no file reading.

- **Where zones come from.** `Load(name)` reads `<folder>/<name>`, the folder named by the `TZDIR` environment variable or
  `/usr/share/zoneinfo`. `Local()` follows the `TZ` variable: empty is UTC; `:name` is `Load(name)`, or the file itself
  when the name starts with `/`; any other text is read as a POSIX rule (`EST5EDT,M3.2.0,M11.1.0`) and, when it is not
  one, loaded as a zone name. With no `TZ`, the file `/etc/localtime` (UTC when it is missing, as POSIX systems do).
- **Files.** Version 1 files are read from their 32-bit data, later ones from their 64-bit data and their footer, the
  POSIX rule for every time after the last transition (an empty footer keeps the last transition's type). Before the
  first transition the file's first type holds (RFC 8536 3.2). Every rule RFC 8536 gives for the layout is checked
  (counts, lengths, increasing times, type indexes, abbreviations ending in a 0 byte, the footer between two newlines
  with nothing after it); a file that breaks one is `Damaged`. Not checked: that the footer agrees with the last
  transition. Files with leap seconds (the `right/` zones) are `NotSupported`: their times count leap seconds, which
  Unix time does not.
- **Rules.** `std offset [dst [offset] [,start[/time],end[/time]]]` as POSIX describes it: names of 3 or more letters or
  `<...>` (letters, digits, `+`, `-`); offsets count hours **west** (`EST5` is UTC-5), the daylight offset one hour
  ahead of standard time when not given; days `Jn` (29 February never counted), `n` (counted) or `Mm.w.d` (weekday d,
  0 Sunday, of week w, 5 the last, of month m); times of day default 02:00 and may be -167 to 167 hours (RFC 8536 3.3.1).
  A daylight name without its start and end days is refused (POSIX leaves those days to each system). A start and an
  end at the same moment means daylight time all year (`EST5EDT,0/0,J365/25`).
- **Local to UTC.** A clock time can be skipped (clocks jump forward) or shown twice (clocks go back). `ToUtc` uses the
  offset in force **just before the change** in both cases: a repeated time is the first of the two moments, a skipped
  time lands as far after the jump as it was into the gap (02:30 on New York's spring morning is 03:30 daylight time).
  `Resolve` gives both answers and how many there are.
- **Windows** keeps its zones in the registry and has no TZif files: `Load`, `TZ=:name` and `Local()` with no `TZ` throw
  `NotSupported` there; a `TZ` holding a POSIX rule works. Windows zone support is listed under
  [Not in the library](#not-in-the-library).

| Name | Signature | What it does |
|---|---|---|
| `Load` | `function Load(string_view name) -> Zone throws ZoneError` | the zone `Europe/Berlin`, `America/New_York`, `UTC` from the system's file; `NotFound`, `BadName` (empty, absolute, `.` or `..` parts, other characters than letters, digits, `_ - + .` and `/`), `Damaged`, `NotSupported` (Windows) |
| `Local` | `function Local() -> Zone throws ZoneError` | the local zone (above) |
| `FromRule` | `function FromRule(string_view rule) -> Zone throws ZoneError` | the zone of a POSIX TZ rule; `BadRule` with what is wrong |
| `FromBytes` | `function FromBytes(string_view name, string_view bytes) -> Zone throws ZoneError` | a TZif file already in memory |
| `Utc` | `function Utc() -> Zone` | UTC: offset 0, `UTC` |
| `Zone` | `public struct Zone` | a zone's transitions, types and rule |
| `Name` | `function Name(this) -> string` | the name it was loaded by (the rule text for `FromRule`) |
| `OffsetAt` | `function OffsetAt(this, long unixSeconds) -> Offset` | the offset in force at a moment |
| `ToLocal` | `function ToLocal(this, time.DateTime utc) -> LocalTime` | a UTC moment as the zone's clock shows it |
| `ToUtc` | `function ToUtc(this, time.DateTime local) -> time.DateTime` | the UTC moment of a wall-clock time (the choice above) |
| `Resolve` | `function Resolve(this, time.DateTime local, ref time.DateTime earlier, ref time.DateTime later) -> int` | 1 (both the one moment), 2 or more (shown twice: the first and the last), 0 (skipped: `earlier` read with the offset after the jump, `later` with the one before) |
| `NextChange` | `function NextChange(this, long after, ref long at) -> bool` | the next moment after `after` at which the offset, abbreviation or daylight flag changes; `false` when there is none |
| `Offset` | `public struct Offset : Equality, Copying` | `seconds` east of UTC, `daylight` (bool), `abbreviation` (`CEST`, `EST`, `+03`) |
| `LocalTime` | `public struct LocalTime : Equality, Copying` | `clock` (the wall-clock fields, a `time.DateTime`) and `offset`; `Iso()` is `2024-07-01T14:00:00+02:00`, `Utc()` the moment in UTC, `Format(pattern)` is `time.DateTime.Format` with `%z` (`+0200`) and `%Z` (`CEST`) |
| `ZoneError` | `public enum ZoneError` | `NotFound`, `BadName`, `Damaged(reason)`, `BadRule(reason)`, `NotSupported(reason)`, `Unreadable(os.IoError)`; `Describe(e)` says it in words |

```okayscript run
import okay.time
import okay.zone

try {
    zone.Zone ny = try zone.FromRule("EST5EDT,M3.2.0,M11.1.0")
    zone.LocalTime l = ny.ToLocal(time.FromUnix(1720108800))
    print($"{l.Iso()} {l.offset.abbreviation} {l.offset.daylight}")
    print(l.Format("%a %d %b %Y %H:%M %Z (%z)"))
    time.DateTime a = time.DateTime()
    time.DateTime b = time.DateTime()
    int n = ny.Resolve(time.DateTime { year = 2024, month = 11, day = 3, hour = 1, minute = 30 }, ref a, ref b)
    print($"{n}: {a.Iso()} or {b.Iso()}")
    print(ny.ToUtc(time.DateTime { year = 2024, month = 3, day = 10, hour = 2, minute = 30 }).Iso())
    long at = 0
    if (ny.NextChange(time.FromUnix(1720108800).UnixSeconds(), ref at)) {
        print(time.FromUnix(at).Iso())
    }
    zone.Zone bad = try zone.FromRule("EST5EDT")
} catch (zone.ZoneError e) {
    print(zone.Describe(e))
}
```

```output
2024-07-04T12:00:00-04:00 EDT true
Thu 04 Jul 2024 12:00 EDT (-0400)
2: 2024-11-03T05:30:00Z or 2024-11-03T06:30:00Z
2024-03-10T07:30:00Z
2024-11-03T06:00:00Z
bad TZ rule: daylight saving time without the days it starts and ends
```

## okay.geo

File: `okayscript/okay/geo.okay`; `import okay.geo`. **Implemented** on all three targets. Positions on the Earth:
latitude and longitude in degrees (north and east positive), distances in metres, bearings in degrees clockwise from
north (0 up to 360). On a sphere: the haversine distance, bearings, the point reached and the midpoint (the radius is
the caller's; `EARTH_RADIUS` is the mean radius, 6371008.8 m). On an ellipsoid (WGS 84 when none is given: a = 6378137
m, f = 1/298.257223563, the standard's two defining constants): T. Vincenty's inverse and direct formulae (Survey
Review, 1975), checked against the test lines of his paper to 1 mm and 0.00001″; for nearly antipodal points the
inverse does not settle and returns false. Also degrees-minutes-seconds text, a box around a point, a PLANAR
point-in-polygon test, geohash text and Web Mercator (EPSG:3857). UTM is not here.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `LatLon` | `struct LatLon { double lat; double lon }` | a position | |
| `EARTH_RADIUS`, `WGS84_A`, `WGS84_F`, `VINCENTY_ROUNDS` | constants | 6371008.8 m; 6378137 m; 1/298.257223563; 200 rounds | |
| `Radians`, `Degrees` | `function Radians(double degrees) -> double` | angle units | |
| `NormalizeLongitude`, `NormalizeBearing` | `function NormalizeLongitude(double lon) -> double` | into -180 (in) to 180 (out); into 0 (in) to 360 (out) | |
| `Distance` | `function Distance(LatLon a, LatLon b, double radius = EARTH_RADIUS) -> double` | great-circle distance (haversine) | |
| `InitialBearing`, `FinalBearing` | `function InitialBearing(LatLon a, LatLon b) -> double` | the bearing to set off on; the bearing on arrival | |
| `Destination` | `function Destination(LatLon start, double bearing, double distance, double radius = EARTH_RADIUS) -> LatLon` | the point reached along a great circle | |
| `Midpoint` | `function Midpoint(LatLon a, LatLon b) -> LatLon` | halfway along the great circle | |
| `Geodesic` | `struct Geodesic { double distance; double initialBearing; double finalBearing }` | what VincentyInverse finds | |
| `VincentyInverse` | `function VincentyInverse(LatLon a, LatLon b, ref Geodesic out, double major = WGS84_A, double flattening = WGS84_F) -> bool` | distance and bearings on the ellipsoid | false: nearly antipodal (no convergence) |
| `VincentyDirect` | `function VincentyDirect(LatLon start, double bearing, double distance, ref LatLon reached, ref double finalBearing, double major = WGS84_A, double flattening = WGS84_F) -> bool` | the point reached on the ellipsoid | false: no convergence |
| `FormatDms` | `function FormatDms(double degrees, bool latitude, unsigned long decimals = 0) -> string` | `51°28′40″N` (seconds with `decimals` digits) | |
| `ParseDms` | `function ParseDms(string_view s, ref double degrees) -> bool` | `51°28′40″N`, `51°28'40"N`, `51 28 40 N`, `N 51 28 40`, `-33.5`, `33°30.5′ S`; south and west negative | false: minutes or seconds of 60 or more, a fraction before the last number, a sign and a letter, a latitude over 90, anything else over 180, other text |
| `Box` | `struct Box { double south; double west; double north; double east }`, `Contains(p) -> bool`, `Center() -> LatLon` | a latitude/longitude box; `west > east` when it crosses the 180th meridian | |
| `BoxAround` | `function BoxAround(LatLon center, double distance, double radius = EARTH_RADIUS) -> Box` | the box around a circle (bounding coordinates); every longitude when it reaches a pole | |
| `InPolygon` | `function InPolygon(LatLon p, List<LatLon> corners) -> bool` | even-odd test with latitude and longitude as flat y and x: for small areas, not across the 180th meridian or a pole | false for fewer than 3 corners |
| `GeohashAlphabet`, `GeohashEncode`, `GeohashDecode` | `function GeohashEncode(LatLon p, unsigned long length) -> string`, `function GeohashDecode(string_view hash, ref Box cell) -> bool` | geohash text (1 to 22 characters) and the cell it stands for | false: empty, too long, a character not in `0123456789bcdefghjkmnpqrstuvwxyz` |
| `ToMercator`, `FromMercator`, `MERCATOR_MAX_LAT` | `function ToMercator(LatLon p, ref double x, ref double y)`, `function FromMercator(double x, double y) -> LatLon` | Web Mercator metres; latitudes held inside ±85.0511287798 | |

```okayscript run
import okay.geo

function main() {
    var paris = geo.LatLon { lat = 48.8566, lon = 2.3522 }
    var london = geo.LatLon { lat = 51.5074, lon = -0.1278 }
    string d = string()
    d.AppendFixed(geo.Distance(paris, london) / 1000.0, 1)
    print($"{d.AsStr()} km")
    geo.Geodesic g = geo.Geodesic()
    if (geo.VincentyInverse(geo.LatLon(), geo.LatLon { lat = 0.0, lon = 1.0 }, ref g)) {
        string e = string()
        e.AppendFixed(g.distance, 3)
        print($"one degree of the equator: {e.AsStr()} m")
    }
    print(geo.FormatDms(51.477777777777778, true))
    double lat = 0.0
    print($"{geo.ParseDms("33°30′S", ref lat)} {lat} {geo.ParseDms("33°75′S", ref lat)}")
    print(geo.GeohashEncode(geo.LatLon { lat = 42.6, lon = -5.6 }, 5))
}
```

```output
343.6 km
one degree of the equator: 111319.491 m
51°28′40″N
true -33.5 false
ezs42
```

## okay.locale

File: `okayscript/okay/locale.okay`; `import okay.locale`. **Implemented** on all three targets. Two parts.

**Translations.** Catalogs are GNU gettext **PO** files (the gettext manual's format): chosen because the file carries
its own plural rule, `Plural-Forms: nplurals=2; plural=(n != 1);`, a small C expression of `n` that this module
evaluates. Read: `#` comments
(`#, fuzzy` marks a message as not to be used), `msgctxt`, `msgid`, `msgid_plural`, `msgstr`, `msgstr[N]`, joined
string lines, C escapes; the header's `Language:` (`de_AT` read as the tag `de-AT`) and `Plural-Forms:` (gettext's
default `nplurals=2; plural=(n != 1);` without it); a charset other than UTF-8 is refused. Empty and fuzzy translations
count as missing. Language tags follow BCP 47 (RFC 5646's syntax, written in its recommended case), and the fallback
chain is RFC 4647's lookup: `de-AT`, `de`, then the last language, then the program's own text.

**Locale data from CLDR 49** (the Unicode Common Locale Data Repository, the latest released version; data under the
Unicode License v3, `okayscript/okay/locale/LICENSE-Unicode.txt`), in the generated module `okay.locale.data`
(`scripts/gen_cldr_tables.py`; rerun it for a newer CLDR). Plural rules for **every language CLDR has** (cardinal and
ordinal, UTS #35 part 3), read and evaluated by our own code: the operands n, i, v, w, f, t, c/e, `and`, `or`, `=`,
`!=`, `%` (and the older `is`, `in`, `within`, `mod`), values and ranges; every `@integer`/`@decimal` sample CLDR gives
in its rules (15,421 numbers) gives its rule's category in the tests. For the **523 locales at CLDR's "modern" coverage**
(the 100 languages that `common/properties/coverageLevels.txt` lists as modern and their regional locales, `en-IN`,
`de-CH`, `pt-PT`, ...; 290 rows kept, the rest equal what their truncated tag finds): the decimal and group marks, the
minus and percent signs and the grouping of the latn numbering system's standard decimal and percent patterns
(minimumGroupingDigits too: `pl` writes 1234 but 12 345; `hi` and `en-IN` group 12,34,567), the month and weekday names
(wide and abbreviated, format context, gregorian calendar), the abbreviated eras and the medium date pattern. A tag is
looked up along `FallbackChain` (de-AT, de, then CLDR's root, which has month names M01 to M12 and the pattern
`y MMM d`); CLDR's own inheritance (parentLocales, root's aliases) was applied by the generator. Not there: likely
subtags (`zh-TW` is looked up as `zh`, write `zh-Hant-TW`), stand-alone month names (L uses the format names), local
digits (always 0-9), and the rest listed under [Not in the library](#not-in-the-library). The functions that read
CLDR's tables are in **`okay.locale.formats`** (`okayscript/okay/locale/formats.okay`; `import okay.locale.formats`, then
`formats.PluralCategory(...)`): only a program that imports it carries the tables (about 72 KB); okay.locale alone
(catalogs, tags, `Fill`, `FormatNumber`, `FormatWithSymbols`, the plural-rule reader) does not.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `ReadPo` | `function ReadPo(string_view source) -> Catalog throws ReadError` | a PO catalog | `ReadError` |
| `ReadError`, `Describe` | `enum ReadError { Invalid(long line, string reason) }` | "line L: reason" | |
| `Catalog` | `struct Catalog`: `Language() -> string_view`, `Count() -> unsigned long`, `Text(id, ref string out, context = "") -> bool`, `PluralText(id, unsigned long n, ref string out, context = "") -> bool`, `PluralForm(n) -> long`, `PluralCount() -> long` | one language's messages | false: no usable translation |
| `PluralRule`, `ParsePluralForms`, `DefaultPluralRule` | `function ParsePluralForms(string_view s) -> PluralRule throws PluralError`; `Count() -> long`, `Select(unsigned long n) -> long` | `nplurals=N; plural=EXPR;` (N 1 to 100; `n`, numbers, `( ) ! * / % + - < > <= >= == != && || ?:`); Select is -1 for a division by zero or a form not below N | `PluralError` (column and reason) |
| `PluralError`, `DescribePluralError` | `enum PluralError { Invalid(long column, string_view reason) }` | "column C: reason" | |
| `Translations` | `Translations(string_view lastLanguage = "en")`; `Add(own Catalog c, string_view tag = "") -> bool`, `Languages() -> List<string>`, `Text(tag, id, context = "") -> string`, `TextFrom(tag, id, ref string language, context = "") -> string`, `Plural(tag, id, idPlural, unsigned long n, context = "") -> string` | catalogs by tag, looked up along the fallback chain; with no translation the text itself (`id`, or `idPlural` when n is not 1) | Add: false without a valid tag |
| `Tag`, `ParseTag` | `struct Tag { string language; List<string> extlangs; string script; string region; List<string> variants; List<string> extensions; string privateUse }`, `Text() -> string`; `function ParseTag(string_view s, ref Tag out) -> bool` | a BCP 47 tag in its parts, in the recommended case (`zh-hant-tw` is `zh-Hant-TW`) | false: bad syntax, `_`, a repeated variant or extension, grandfathered tags |
| `FallbackChain` | `function FallbackChain(string_view tag, string_view last = "") -> List<string>` | `de-AT`, `de`, then `last`'s chain | empty for a bad tag |
| `Fill` | `function Fill(string_view pattern, Map<string, string> values, ref string out) -> bool` | `{name}` replaced at run time, `{{` and `}}` are braces | false: unknown or empty name, unclosed `{`, lone `}` |
| `FormatNumber` | `function FormatNumber(double v, unsigned long decimals, char decimalMark = '.', char groupMark = ',') -> string` | `1.234.567,89` with the caller's marks, groups of three | |
| `formats.PluralCategory` | `function PluralCategory(string_view tag, string_view number, bool ordinal = false) -> string_view` | CLDR's category of the number written as `number` (`[-]digits[.digits][c\|e digits]`; "1" and "1.0" can differ): `"zero"`, `"one"`, `"two"`, `"few"`, `"many"` or `"other"`; cardinal ("3 files") or ordinal ("3rd") | `""` for text that is not such a number |
| `PluralRules`, `formats.PluralRulesFor`, `ParsePluralRules` | `function PluralRulesFor(string_view tag, bool ordinal = false) -> PluralRules`; `function ParsePluralRules(string_view s) -> PluralRules throws PluralError`; `Category(string_view number) -> string_view`, `Categories() -> List<string>` | a language's rules (the first tag of the chain CLDR has rules for, else root: only `other`), or rules written `one: i = 1 and v = 0; few: ...; other:` in CLDR's syntax (samples after `@` are skipped) | `PluralError`: unknown category, a category twice, `other` with a condition or not last, a bad operand, `% 0`, a range whose end is below its start |
| `NumberSymbols`, `formats.NumberSymbolsFor`, `FormatWithSymbols` | `struct NumberSymbols { string decimal; string group; string minus; string percent; long minimumGrouping; long primaryGroup; long secondaryGroup; string percentBefore; string percentAfter; long percentPrimary; long percentSecondary }`; `function NumberSymbolsFor(string_view tag) -> NumberSymbols` | the locale's marks (strings: `fr`'s group is U+202F, `ar`'s minus has a U+200E mark) | root's for an unknown or bad tag |
| `formats.FormatNumberFor`, `formats.FormatPercentFor` | `function FormatNumberFor(double v, unsigned long decimals, string_view tag) -> string`; `function FormatPercentFor(double v, unsigned long decimals, string_view tag) -> string` | `1.234.567,89` (de), `12,34,567.89` (hi); `25 %` (de, v = 0.25), `%25` (tr); a negative number with the locale's minus sign before it | |
| `formats.MonthName`, `formats.DayName` | `function MonthName(string_view tag, int month, bool abbreviated = false) -> string`; `function DayName(string_view tag, int weekday, bool abbreviated = false) -> string` | `février`; `Di.`: month 1 to 12, weekday 1 Monday to 7 Sunday (okay.time's `Weekday()`) | `""` outside those |
| `formats.DatePattern`, `formats.FormatDate`, `formats.FormatDatePattern` | `function DatePattern(string_view tag) -> string`; `function FormatDate(time.DateTime t, string_view tag) -> string`; `function FormatDatePattern(time.DateTime t, string_view pattern, string_view tag) -> string` | the medium date (`Nov 14, 2023`, `14.11.2023`); a CLDR pattern: `G` era, `y` `yy` `yyyy` year of the era, `M`/`L` 1-2 number, 3 abbreviated, 4 wide name, `d` `dd`, `E`-`EEE` / `EEEE` weekday, `H` `m` `s`, `'text'` and `''` (other letters are copied) | |
| `formats.CldrVersion` | `function CldrVersion() -> string_view` | `"49"` | |

```okayscript run
import okay.locale
import okay.locale.formats
import okay.time

function main() {
    try {
        var de = try locale.ReadPo("msgid \"\"\nmsgstr \"Language: de\\nPlural-Forms: nplurals=2; plural=(n != 1);\\n\"\n\nmsgid \"Hello\"\nmsgstr \"Hallo\"\n\nmsgid \"{count} file\"\nmsgid_plural \"{count} files\"\nmsgstr[0] \"{count} Datei\"\nmsgstr[1] \"{count} Dateien\"\n")
        var tr = locale.Translations("en")
        tr.Add(de)
        print(tr.Text("de-AT", "Hello"))
        print(tr.Text("fr", "Hello"))
        Map<string, string> values = Map<string, string>()
        values.Set(string("count"), string("3"))
        string shown = string()
        locale.Fill(tr.Plural("de-AT", "{count} file", "{count} files", 3).AsStr(), values, ref shown)
        print(shown)
        print(locale.FallbackChain("zh-hant-tw", "en").Join(" "))
        print(locale.FormatNumber(1234567.891, 2, ',', '.'))
        print(formats.FormatNumberFor(1234567.891, 2, "hi"))
        print(formats.PluralCategory("ru", "22"))
        print(formats.PluralCategory("en", "23", true))
        print(formats.FormatDate(time.DateTime { year = 2023, month = 11, day = 14 }, "de"))
        print(formats.FormatDatePattern(time.DateTime { year = 2023, month = 11, day = 14 }, "EEEE d MMMM y", "fr"))
    } catch (locale.ReadError e) {
        print(locale.Describe(e))
    }
    try {
        var bad = try locale.ParsePluralForms("nplurals=2; plural=(n != 1;")
        print(bad.Count())
    } catch (locale.PluralError e) {
        print(locale.DescribePluralError(e))
    }
}
```

```output
Hallo
Hello
3 Dateien
zh-Hant-TW zh-Hant zh en
1.234.567,89
12,34,567.89
few
few
14.11.2023
mardi 14 novembre 2023
column 27: a '(' without its ')'
```

## okay.config

File: `okayscript/okay/config.okay`; `import okay.config`. **Implemented** on all three targets. A program's settings
from layers, each later one overriding the earlier: defaults, files (TOML, INI or JSON, read by
[okay.toml](#okaytoml), [okay.ini](#okayini) and [okay.dynamic](#okaydynamic)'s ParseJson: no parser of its own),
environment variables with a prefix, the command line. Keys are dotted paths: TOML's `[server]` `port = 8080`, INI's
section `server` key `port` and JSON's `{"server": {"port": 8080}}` are all `server.port`. `APP_SERVER_PORT` with the
prefix `APP_` is `server.port` (lower case, `_` a dot, `__` a `_`); the command line's `--server.port=8080` too (other
arguments are given back; okay.os.cmdline wants its options declared first, which a free set of keys is not). The
`Get...` getters give their default for a missing key or a value of another kind; the `Require...` getters throw a
`ConfigError` that names the key and every place it was looked for, or the layer a wrong value came from.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Config` | `Config()` | no layers yet | |
| `Set`, `SetDefault` | `function Set(ref this, string_view key, own dynamic value, string_view layer = "set")`, `SetDefault(key, value)` (layer "defaults") | one key | |
| `AddTree` | `function AddTree(ref this, dynamic tree, string_view layer)` | a map of maps, flattened into dotted keys | |
| `AddToml`, `AddIni`, `AddJson` | `function AddToml(ref this, string_view source, string_view layer) throws ConfigError` | a text in that format as a layer | `ReadFailed` (the reader's error, or JSON that is not an object) |
| `AddFile` | `function AddFile(ref this, string_view path, bool optional = false) throws ConfigError` | by extension: `.toml`, `.ini`/`.cfg`, `.json`; a missing optional file is skipped | `ReadFailed` |
| `AddEnvironment` | `function AddEnvironment(ref this, string_view prefix)` | each variable starting with `prefix` (case counts) | |
| `AddArguments` | `function AddArguments(ref this, List<string> args) -> List<string>` | each `--key=value`; the rest given back (all after `--`) | |
| `Has`, `Source`, `Keys` | `Has(key) -> bool`, `Source(key) -> string_view`, `Keys() -> List<string>` | is it set; the layer it came from ("defaults", a path, "environment variable APP_X", "command line --x"); every key | |
| `Get`, `GetLong`, `GetDouble`, `GetBool`, `GetList` | `function GetLong(this, string_view key, long def = 0) -> long` ... | text; a whole number (also from text "8080"); a double; a bool (true/false, yes/no, on/off, 1/0); a list of texts (a list, or text split at commas) | the default |
| `Require`, `RequireLong`, `RequireDouble`, `RequireBool`, `RequireList` | `function RequireLong(this, string_view key) -> long throws ConfigError` ... | the same without a default | `Missing`, `WrongKind` |
| `ConfigError`, `Describe` | `enum ConfigError { Missing(string key, string lookedIn), WrongKind(string key, string layer, string_view wanted), ReadFailed(string source, string reason) }` | the error in words | |

```okayscript run
import okay.config
import okay.os

function main() {
    var c = config.Config()
    c.SetDefault("server.port", FromLong(80))
    c.SetDefault("server.host", FromText("localhost"))
    try {
        try c.AddToml("[server]\nport = 8080\n", "app.toml")
    } catch (config.ConfigError e) {
        print(config.Describe(e))
    }
    try {
        try os.SetEnv("DEMO_SERVER_HOST", "example.org")
    } catch (os.IoError e) {
        print(os.ErrorText(e))
    }
    c.AddEnvironment("DEMO_")
    List<string> args = List<string>()
    args.Push(string("--server.port=9000"))
    args.Push(string("--verbose"))
    List<string> rest = c.AddArguments(args)
    print($"{c.Get("server.host").AsStr()} from {c.Source("server.host")}")
    print($"{c.GetLong("server.port")} from {c.Source("server.port")}; left: {rest.Join(" ")}")
    try {
        print(try c.RequireLong("server.timeout"))
    } catch (config.ConfigError e) {
        print(config.Describe(e))
    }
}
```

```output
example.org from environment variable DEMO_SERVER_HOST
9000 from command line --server.port; left: --verbose
server.timeout is not set (looked in: defaults, app.toml, environment variable DEMO_SERVER_TIMEOUT, command line --server.timeout=...)
```

## okay.compress

File: `okayscript/okay/compress.okay`; `import okay.compress`. **Implemented** on all three targets. DEFLATE (RFC 1951)
and its two wrappers, zlib (RFC 1950) and gzip (RFC 1952), both ways. This is the engine's one decoder and one
encoder: `engine.core.inflate` and `engine.core.deflate` keep only their C interfaces on top of it, and the interop
tests still compare it with the engine's C++ (same bytes, results and error messages). Bytes go in as a `string_view`
and come out as a `string`. Every decompression takes a limit on the output size: a few bytes of DEFLATE can stand for
up to 1032 times as many (a "decompression bomb"), and a stream that would decode to more is refused before the extra
bytes are made. The encoder has one setting besides storing (no levels): LZ77 with hash chains (32 KiB window, chains
of 48), then a dynamic-Huffman block, or stored blocks where those are smaller.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `STORED`, `NORMAL` | `const int` | how to compress: stored blocks only (5 bytes more per 65,535), or look for repeats and Huffman-code them | |
| `CompressRaw` | `function CompressRaw(string_view data, int how = NORMAL) -> string` | raw DEFLATE: no header, no checksum (what ZIP stores) | |
| `CompressZlib` | `function CompressZlib(string_view data, int how = NORMAL) -> string` | header `78 9C` (`78 01` for `STORED`), the DEFLATE data, Adler-32 most significant byte first | |
| `CompressGzip` | `function CompressGzip(string_view data, int how = NORMAL, GzipHeader header = GzipHeader()) -> string` | one gzip member: the header (name, comment, time, OS byte, text flag from `header`), the DEFLATE data, CRC-32 and size | |
| `DecompressRaw` | `function DecompressRaw(string_view data, unsigned long limit) -> string throws DecompressError` | the bytes of a raw DEFLATE stream that fills `data` exactly | `Damaged` (including bytes after the stream), `OverLimit` |
| `DecompressZlib` | `function DecompressZlib(string_view data, unsigned long limit) -> string throws DecompressError` | header, data and Adler-32 checked; nothing may follow | `Damaged`, `OverLimit` |
| `DecompressGzip` | `function DecompressGzip(string_view data, unsigned long limit, bool oneMember = false) -> string throws DecompressError` | every member one after another (a gzip file is a series of members), each CRC-32 and size checked; `oneMember`: exactly one, nothing after it; `limit` counts all members | `Damaged`, `OverLimit` |
| `ReadGzipHeader` | `function ReadGzipHeader(string_view data) -> GzipHeader throws DecompressError` | the first member's header fields, without decoding the data | `Damaged` |
| `GzipHeader` | `struct GzipHeader { string name, string comment, long modified = 0, int os = 255, bool text = false }` | FNAME, FCOMMENT, MTIME (Unix seconds, 0: not given), OS, FTEXT | |
| `DecompressError`, `Describe` | `enum DecompressError { Damaged(string_view reason), OverLimit(unsigned long limit) }` | the reason in words ("invalid deflate code", "gzip checksum mismatch", ...), or "decoded data larger than the limit of N bytes" | |
| `InflateInto`, `DeflateInto`, `DeflateScratchSize`, `Message` | pointers and a `grow` callback | for C interfaces only (the engine's `okay_inflate` and `okay_deflate`): the caller's buffer and scratch memory, not OkayScript's heap | |

Not done: the gzip header's own CRC-16 (FHCRC) is skipped, not checked; a preset dictionary in zlib (FDICT) is refused;
there is no streaming (piece by piece) interface: the whole input and output are in memory.

```okayscript run
import okay.compress
import okay.text

var z = compress.CompressZlib("hello hello hello hello hello")
try {
    string back = try compress.DecompressZlib(z, 1000)
    print($"{back.Length()} bytes back: {back}")
    string tooMuch = try compress.DecompressZlib(z, 10)
    print(tooMuch)
} catch (compress.DecompressError e) {
    print(compress.Describe(e))
}
print(text.HexEncode(compress.CompressRaw("abc", compress.STORED)))
```

```output
29 bytes back: hello hello hello hello hello
decoded data larger than the limit of 10 bytes
010300fcff616263
```

## okay.archive

File: `okayscript/okay/archive.okay`; `import okay.archive`. **Implemented** on all three targets. What okay.zip and
okay.tar share, so both check names and write files the same way: the error type and the writing of one extracted
entry.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `ArchiveError`, `Describe` | `enum ArchiveError { Damaged(string_view reason), Unsupported(string reason), OverLimit(unsigned long limit), UnsafeName(string name), FileFailed(string path, os.IoError error) }` | what reading, extracting or writing an archive throws, and its words | |
| `PathInside` | `function PathInside(string_view folder, string_view name) -> string throws ArchiveError` | `fs.JoinInside`, or `UnsafeName` | `UnsafeName` |
| `Save` | `function Save(string_view folder, string_view name, bool isFolder, string_view data) throws ArchiveError` | one entry written under `folder`: a folder made, or a file written (its folders made first) | `UnsafeName`, `FileFailed` |

## okay.zip

File: `okayscript/okay/zip.okay`; `import okay.zip` (and `import okay.archive` to name `archive.ArchiveError`).
**Implemented** on all three targets. ZIP archives in memory, written from PKWARE's APPNOTE.TXT (6.3.x): the local
file header, the central directory, the end record, ZIP64's end record, locator and extra field, the MS-DOS date and
time. Reading takes the central directory as the truth and checks each local header against it, checks every offset
and length, and checks each entry's size and CRC-32 when it is extracted; an entry larger than the caller's limit is
refused before anything is decoded. Writing makes stored or deflated entries with their sizes in the local headers,
Unix modes (0644 files, 0755 folders), flag bit 11 for UTF-8 names, and ZIP64 records when there are 65,535 entries or
more or a size or place does not fit 32 bits.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `STORED`, `DEFLATED` | `const int` (0 and 8) | APPNOTE's method numbers | |
| `Entry` | `struct Entry { string name, string comment, unsigned long size, unsigned long packedSize, int method, unsigned int crc, time.DateTime modified, bool folder, bool utf8, bool encrypted, unsigned int unixMode }` | one directory entry; `modified` is the DOS time as written (2-second steps, no zone); `unixMode` 0 when not made on Unix | |
| `Read` | `function Read(string_view bytes) -> List<Entry> throws archive.ArchiveError` | the entries, in the directory's order (ZIP64 read too) | `Damaged`, `Unsupported` (split archives) |
| `Find` | `function Find(List<Entry> entries, string_view name) -> long` | the index of `name` (the last one), or -1 | |
| `Extract` | `function Extract(string_view bytes, Entry entry, unsigned long limit) -> string throws archive.ArchiveError` | the entry's bytes, checked | `OverLimit`, `Damaged` (CRC-32, sizes, headers), `Unsupported` (encrypted, other methods) |
| `ExtractAll` | `function ExtractAll(string_view bytes, string_view folder, unsigned long limit) -> unsigned long throws archive.ArchiveError` | every entry under `folder` (every name checked first; symbolic links left out; at most `limit` bytes in all); the files written | as `Extract`, `UnsafeName`, `FileFailed` |
| `Writer` | `struct Writer`: `Add(name, content, int method = DEFLATED, time.DateTime modified = 1980-01-01) throws`, `AddFolder(name, modified) throws`, `Finish(string_view comment = "") -> string` | makes an archive; `DEFLATED` stores an entry that would not shrink; a name that `fs.JoinInside` refuses is `UnsafeName` | `UnsafeName`, `Unsupported` (a method other than 0 and 8) |
| `FromDos`, `ToDos` | `function FromDos(unsigned int date, unsigned int time) -> time.DateTime`, `function ToDos(time.DateTime t) -> unsigned int` | APPNOTE 4.4.6's DOS date and time (an impossible date gives 1980-01-01; years outside 1980-2107 are clamped) | |

Not done: encryption (cryptography, not ours to write), other methods than stored and deflated, split archives, data
descriptors when writing (reading takes sizes from the directory, so archives that use them are read), names in IBM
code page 437 are not converted (they are returned as bytes), the "extended timestamp" and other extra fields.

```okayscript run
import okay.zip
import okay.archive
import okay.time

var w = zip.Writer()
try {
    try w.Add("notes/hello.txt", "hello, archive", zip.DEFLATED, time.FromUnix(1700000000))
    string bytes = w.Finish()
    foreach (e in try zip.Read(bytes)) {
        print($"{e.name}: {e.size} bytes, {e.modified.Iso()}, \"{try zip.Extract(bytes, e, 1000)}\"")
    }
    try w.Add("../escape.txt", "no")
} catch (archive.ArchiveError e) {
    print(archive.Describe(e))
}
```

```output
notes/hello.txt: 14 bytes, 2023-11-14T22:13:20Z, "hello, archive"
unsafe entry name "../escape.txt"
```

## okay.tar

File: `okayscript/okay/tar.okay`; `import okay.tar` (and `import okay.archive` to name `archive.ArchiveError`).
**Implemented** on all three targets. tar archives in memory, written from POSIX.1-1988's ustar format (512-byte
blocks, octal fields, the header checksum, the name split into prefix and name) and POSIX.1-2001's pax extended
headers (`path`, `linkpath`, `size`, `mtime`, `uid`, `gid`, `uname`, `gname`). Reading checks every header's checksum
and every size; it reads GNU's older `"ustar  "` magic and pre-POSIX headers too. Links are reported, never made.
Writing makes ustar headers, a pax header first for a name ustar cannot hold or a size of 8 GiB or more, and pads to
whole 10,240-byte records. Gzip (`.tar.gz`) goes through okay.compress.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `FILE`, `FOLDER`, `LINK`, `HARD_LINK`, `OTHER` | `const int` | what an entry is (typeflag `0`, `5`, `2`, `1`, and devices, FIFOs, other letters) | |
| `Entry` | `struct Entry { string name, int kind, unsigned long size, unsigned int mode, long modified, string linkName, unsigned long uid, unsigned long gid, string userName, string groupName }` | one entry; `modified` in Unix seconds; `linkName` a link's target (text only) | |
| `Read` | `function Read(string_view bytes) -> List<Entry> throws archive.ArchiveError` | the entries in order (pax values applied to the entry they describe) | `Damaged`, `Unsupported` (GNU `L`/`K` records, base-256 numbers) |
| `Extract` | `function Extract(string_view bytes, Entry entry, unsigned long limit) -> string throws archive.ArchiveError` | a file's bytes ("" for other kinds) | `OverLimit`, `Damaged` |
| `ExtractAll` | `function ExtractAll(string_view bytes, string_view folder, unsigned long limit) -> unsigned long throws archive.ArchiveError` | files and folders under `folder` (names checked first, at most `limit` bytes); the files written | `UnsafeName`, `OverLimit`, `FileFailed` |
| `FromGzip` | `function FromGzip(string_view gz, unsigned long limit) -> string throws archive.ArchiveError` | the tar bytes inside a `.tar.gz` | `Damaged`, `OverLimit` |
| `Writer` | `struct Writer`: `Add(name, content, unsigned int mode = 420, long modified = 0) throws`, `AddFolder(name, unsigned int mode = 493, long modified = 0) throws`, `Finish() -> string`, `FinishGzip() -> string` | makes an archive (uid and gid 0, no user names) | `UnsafeName` |

Not done: GNU's long-name records and base-256 numbers (refused), global pax headers (`g`, skipped), sparse files,
writing links, devices and FIFOs, and keeping uid, gid and user names when writing.

```okayscript run
import okay.tar
import okay.archive

var w = tar.Writer()
try {
    try w.AddFolder("data")
    try w.Add("data/a.txt", "first", 420, 1700000000)
    string gz = w.FinishGzip()
    string bytes = try tar.FromGzip(gz, 1000000)
    foreach (e in try tar.Read(bytes)) {
        print($"{e.name} kind {e.kind} size {e.size} mode {e.mode} [{try tar.Extract(bytes, e, 100)}]")
    }
} catch (archive.ArchiveError e) {
    print(archive.Describe(e))
}
```

```output
data/ kind 1 size 0 mode 493 []
data/a.txt kind 0 size 5 mode 420 [first]
```

## okay.image

File: `okayscript/okay/image.okay`; `import okay.image`. **Implemented** on all three targets (tests
`run/image_basic`, `run/media_fuzz`, `panic/image_outside`). Pictures in memory and the Netpbm, BMP and TGA files,
written from the Netpbm format descriptions, Microsoft's BITMAPINFOHEADER / BITMAPV4HEADER / BITMAPV5HEADER
documentation and the Truevision TGA 2.0 specification. An `Image` has a width, a height and 1 to 4 channels of 8 bits
(`GRAY`, `GRAY_ALPHA`, `RGB`, `RGBA`, in that order inside a pixel), rows from the top. Colours are straight (not
premultiplied) unless you call `Premultiply`. Files are untrusted input: sizes are checked against the bytes there
before anything is made, images above `MAX_PIXELS` (2^28) are refused, and damaged files are an `ImageError`, never a
panic or a read outside the bytes. **PNG** (2026-12-12, **Implemented**, three targets, `run/image_png`): every colour type and bit depth, Adam7 interlacing, tRNS transparency, each chunk's CRC-32 checked, with zlib's DEFLATE from okay.compress; written as 8-bit, not interlaced. **GIF and JPEG reading** (2026-12-12, **Implemented**, three targets, `run/image_gif`, `run/image_jpeg`, and the hand-made files of `run/image_gif_spec`, `run/image_jpeg_spec`): GIF from the GIF89a specification (every frame with its delay and disposal, local and global colour tables, transparency, interlacing, LZW up to 12-bit codes); JPEG from ITU-T T.81 and JFIF 1.02 (baseline, extended and progressive DCT, 8-bit, Huffman coded, grey or YCbCr with any sampling factors 1 to 4, restart intervals, 8 and 16-bit quantisation tables, the Exif orientation reported). Not there: writing GIF or JPEG; JPEG with arithmetic coding, lossless or hierarchical coding, 12-bit samples, 2 or 4 components (CMYK, YCCK) or a DNL height; GIF's background colour (disposal 2 clears to transparent) and loop count. The PNG row filters moved here from the engine port `engine/core/png_filter.okay` (it keeps only its C interface; `png_filter_compare` still checks them against the engine's C++).

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Image` | `struct Image { int width; int height; int channels; List<unsigned char> pixels }` | the picture; `img.Get(x, y) -> Color`, `img.Set(x, y, Color)` (grey images take `Luma`, no alpha channel drops alpha), `img.Copy()`, `img.Stride()`, `img.Inside(x, y)` | `Get`/`Set` outside the image panic |
| `Color`, `Rgba` | `struct Color { unsigned char r; g; b; a }`, `function Rgba(int r, int g, int b, int a = 255) -> Color` | one pixel (values outside 0 to 255 are clamped by `Rgba`) | |
| `Blank` | `function Blank(int width, int height, int channels = RGBA) -> Image` | every byte 0 | negative size or channels outside 1 to 4 panic |
| `Luma` | `function Luma(Color c) -> unsigned char` | grey of a colour: (77 r + 150 g + 29 b + 128) / 256 (BT.601's weights) | |
| `Crop` | `function Crop(Image img, int x, int y, int w, int h) -> Image` | the part inside both the rectangle and the image (0 x 0 when none) | |
| `FlipHorizontal`, `FlipVertical`, `Rotate90`, `Rotate180`, `Rotate270` | `function Rotate90(Image img) -> Image` | mirror images and quarter turns (90 is clockwise) | |
| `Resize`, `Filter` | `function Resize(Image img, int width, int height, Filter filter = Filter.Bilinear) -> Image`; `enum Filter { Nearest, Bilinear, Box }` | Nearest: the pixel under each new centre; Bilinear: the four around it (edges repeated); Box: the exact area average (whole-number weights), the one for shrinking a lot. Each channel on its own, rounded | negative size panics |
| `Convert` | `function Convert(Image img, int channels) -> Image` | another channel count: to grey by `Luma`, grey copied to R, G, B, new alpha 255, dropped alpha dropped | channels outside 1 to 4 panic |
| `Premultiply`, `Unpremultiply` | `function Premultiply(ref Image img)` | colour times alpha / 255 (rounded) and back; images with no alpha are left as they are | |
| `Over` | `function Over(Color src, Color dst) -> Color` | Porter and Duff's "over" on straight colours, in whole numbers, rounded | |
| `Paste` | `function Paste(ref Image dst, Image src, int x, int y, bool blend = true)` | `src` put in at (x, y), drawn `Over` what is there or (blend false) replacing it; the parts outside are left out | |
| `FillRect` | `function FillRect(ref Image img, int x, int y, int w, int h, Color color, bool blend = false)` | a rectangle set to a colour, or drawn `Over` | |
| `Read` | `function Read(string_view bytes) -> Image throws ImageError` | by the first bytes: `BM` BMP, `P1` to `P7` Netpbm, the PNG signature PNG, `GIF8` GIF (its first picture), `FF D8 FF` JPEG, anything else TGA | `ImageError` |
| `ReadGif`, `ReadGifFrames`, `GifFrame` | `function ReadGif(string_view d) -> Image throws ImageError`; `function ReadGifFrames(string_view d) -> List<GifFrame> throws ImageError`; `struct GifFrame { Image image; int delay; int disposal; int left; int top; int width; int height }` | GIF87a and GIF89a: `ReadGif` the first picture on a transparent canvas of the logical screen's size (RGBA; the transparent index gives alpha 0); `ReadGifFrames` every frame as the whole canvas once it is drawn, with its delay (hundredths of a second), disposal (2 clears the frame's rectangle to transparent, 3 puts back what was there) and rectangle. Interlaced frames, local tables, LZW codes up to 12 bits; extensions other than the Graphic Control Extension passed over; a missing trailer after a whole frame is accepted; all frames together at most `MAX_PIXELS` | `ImageError` (an LZW code out of range, an index past the colour table, data too short for the frame, a cut file) |
| `ReadJpeg` | `function ReadJpeg(string_view d) -> Image throws ImageError` | SOF0, SOF1 and SOF2 (progressive: spectral selection and successive approximation), 8-bit, Huffman coded; 1 component (GRAY) or 3 (RGB from YCbCr by JFIF 1.02, or taken as RGB when an Adobe APP14 segment says transform 0); sampling factors 1 to 4 (4:4:4, 4:2:2, 4:2:0, 4:4:0...), chroma repeated over the pixels it covers; restart intervals; 8 and 16-bit quantisation tables. The inverse DCT is T.81's formula (A.3.3) in double precision, rounded once, so flat blocks come back exactly. The Exif orientation is not applied | `ImageError` (arithmetic, lossless, hierarchical, 12-bit, CMYK/YCCK and DNL files named as not read; bad markers, Huffman tables or codes, missing restart markers, a cut file, data too short for the size) |
| `ReadJpegInfo`, `JpegInfo` | `function ReadJpegInfo(string_view d) -> JpegInfo throws ImageError`; `struct JpegInfo { int width; int height; int components; bool progressive; int orientation; bool jfif; bool adobe; int adobeTransform }` | the headers up to the first scan, without decoding it: size, components, progressive or not, the Exif Orientation tag (1 to 8, 1 when there is none: 6 means turn it a quarter clockwise with `Rotate90`, 8 with `Rotate270`, 3 with `Rotate180`), and the JFIF and Adobe segments | `ImageError` |
| `ReadNetpbm`, `WriteNetpbm` | `function ReadNetpbm(string_view d) -> Image throws ImageError`; `function WriteNetpbm(Image img) -> string` | reads P1 to P7 (plain and raw, maxval up to 65535 scaled to 8 bits, `#` comments); writes P5 (grey), P6 (RGB) or P7 PAM (with alpha) | `ImageError` |
| `ReadBmp`, `WriteBmp` | `function ReadBmp(string_view d) -> Image throws ImageError`; `function WriteBmp(Image img) -> string` | reads 1, 4, 8-bit paletted, 16, 24 and 32-bit, BI_RGB and BI_BITFIELDS (RGBA when there is an alpha mask), bottom-up and top-down; writes 24-bit, or 32-bit with a BITMAPV4HEADER when there is alpha | `ImageError` (also for run-length, JPEG or PNG inside, and the OS/2 header) |
| `ReadTga`, `WriteTga` | `function ReadTga(string_view d) -> Image throws ImageError`; `function WriteTga(Image img, bool rle = false) -> string` | reads types 1, 2, 3, 9, 10, 11 (colour-mapped, true-colour, grey; 15, 16, 24, 32 bits; any origin); writes grey, 24 or 32-bit, top row first, run-length packets inside rows when asked | `ImageError` |
| `ReadPng`, `WritePng` | `function ReadPng(string_view d) -> Image throws ImageError`; `function WritePng(Image img) -> string` | reads colour types 0, 2, 3, 4, 6 at bit depths 1 to 16 (16-bit samples keep their high byte; sub-byte grey scaled to 0..255), interlaced or not; tRNS becomes an alpha channel; ancillary chunks passed over, an unknown critical chunk refused; the image data may not decode to more than the image needs. Writes grey, grey+alpha, RGB or RGBA at 8 bits, rows filtered as `PngFilterRows` chooses, one zlib IDAT | `ImageError` |
| `ImageError`, `Describe` | `enum ImageError { Invalid(string_view reason) }` | what was wrong with the file | |
| `PngFilterRows`, `PngUnfilterRow`, `Paeth` | `function PngFilterRows(unsigned char[] pixels, unsigned long stride, unsigned long h, unsigned long bpp, unsigned char[] raw)`; `function PngUnfilterRow(int ft, unsigned char[] curRow, unsigned char[] prevRow, unsigned long bpp) -> bool` | the PNG row filters (PNG specification section 9): each row with the filter whose bytes have the smallest sum of absolute values, and undoing one row's filter (false for a filter above 4) | slices too short panic |
| `GRAY`, `GRAY_ALPHA`, `RGB`, `RGBA`, `MAX_PIXELS` | `const int`, `const unsigned long` | channel counts; the largest image a reader makes | |

```okayscript run
import okay.image

var img = image.Blank(2, 1, image.RGB)
img.Set(0, 0, image.Rgba(255, 0, 0))
img.Set(1, 0, image.Rgba(0, 0, 255))
var turned = image.Rotate90(img)
print($"{turned.width}x{turned.height}, top {turned.Get(0, 0).r}, bottom {turned.Get(0, 1).b}")
string bmp = image.WriteBmp(img)
try {
    var back = try image.Read(bmp.AsStr())
    var wide = image.Resize(back, 4, 1)
    print($"BMP {bmp.Length()} bytes; resized: {wide.Get(1, 0).r} {wide.Get(2, 0).r}")
    var gray = image.Convert(back, image.GRAY)
    print(image.WriteNetpbm(gray).Length())
    var cut = try image.Read("P5 2 2 255\n")
} catch (image.ImageError e) {
    print(image.Describe(e))
}
```

```output
1x2, top 255, bottom 255
BMP 62 bytes; resized: 191 64
13
Netpbm: the raster is cut short
```

Reading a GIF and a JPEG's headers: the bytes here are the well-known 43-byte transparent GIF and a JPEG cut down to
its frame header (32 x 16, one component), which `ReadJpegInfo` reads and `ReadJpeg` refuses, as it has no scan.

```okayscript run
import okay.image

string gif = string()
foreach (b in [71, 73, 70, 56, 57, 97, 1, 0, 1, 0, 128, 0, 0, 255, 255, 255, 0, 0, 0, 33, 249, 4, 1, 0, 0, 0, 0, 44, 0,
               0, 0, 0, 1, 0, 1, 0, 0, 2, 2, 68, 1, 0, 59]) { gif.PushByte(b as unsigned char) }
string jpeg = string()
foreach (b in [0xFF, 0xD8, 0xFF, 0xC0, 0, 11, 8, 0, 16, 0, 32, 1, 1, 0x11, 0, 0xFF, 0xD9]) { jpeg.PushByte(b as unsigned char) }
try {
    var dot = try image.Read(gif.AsStr())
    print($"GIF {dot.width}x{dot.height}, {dot.channels} channels, alpha {dot.Get(0, 0).a}")
    var info = try image.ReadJpegInfo(jpeg.AsStr())
    print($"JPEG {info.width}x{info.height}, {info.components} component, orientation {info.orientation}")
    var pic = try image.ReadJpeg(jpeg.AsStr())
} catch (image.ImageError e) {
    print(image.Describe(e))
}
```

```output
GIF 1x1, 4 channels, alpha 0
JPEG 32x16, 1 component, orientation 1
JPEG: the file has no scan
```

## okay.audio

File: `okayscript/okay/audio.okay`; `import okay.audio`. **Implemented** on all three targets (tests `run/audio_sound`,
`run/media_fuzz`). Sounds in memory and WAV files. A `Sound` holds a sample rate, a channel count and interleaved float
samples (-1 to 1 is full scale). The WAV reader is the engine's (moved here from the engine port
`engine/audio/wav.okay`, which keeps only its C interface `wav_c.okay`; `wav_compare` still checks it against the
engine's C++): PCM 1 to 32 bits, IEEE float 32 and 64, A-law, mu-law, Microsoft and IMA ADPCM, and
WAVE_FORMAT_EXTENSIBLE, with size limits for untrusted files. The rest is written from the RIFF/WAVE layout and plain
arithmetic; the cubic resampler is Keys's cubic convolution (1981) with a = -1/2.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Sound` | `struct Sound { int sampleRate; int channels; List<float> samples }` | the sound; `s.Frames()`, `s.Seconds() -> double`, `s.At(frame, channel) -> float`, `s.Copy()` | `At` past the end panics |
| `Silence` | `function Silence(int sampleRate, int channels, unsigned long frames) -> Sound` | that many frames of 0 | channels below 1 panic |
| `ReadWav` | `function ReadWav(string_view bytes) -> Sound throws AudioError` | a WAV file (default limits); warnings such as a cut data chunk keep what could be read | `AudioError` with the reader's code and text |
| `WriteWav`, `SampleFormat`, `FormatBits` | `function WriteWav(Sound s, SampleFormat format = SampleFormat.Pcm16) -> string`; `enum SampleFormat { Pcm8, Pcm16, Pcm24, Pcm32, Float32 }` | RIFF/WAVE with a 16-byte `fmt ` (PCM) or 18-byte one and a `fact` chunk (float); PCM clamped and rounded (halves to even), so a file read and written gives the same bytes. Not WAVE_FORMAT_EXTENSIBLE | over 4 GB panics |
| `ToInteger` | `function ToInteger(float v, int bits) -> long` | one sample as a `bits`-bit signed number (clamped, times 2^(bits-1), rounded) | |
| `FromS16`, `ToS16List`, `ToS16` | `function FromS16(short[] samples, int sampleRate, int channels) -> Sound`; `function ToS16List(Sound s) -> List<short>` | 16-bit samples to and from a Sound | |
| `ToMono`, `ToStereo` | `function ToMono(Sound s) -> Sound` | mono: the channels averaged; stereo: mono on both sides, stereo kept, more channels the first two | |
| `Gain`, `Clip`, `Peak`, `Normalize` | `function Normalize(ref Sound s, float target = 1.0) -> float` | times a gain; clamped to -1 to 1 (NaN to 0; returns how many changed); the largest absolute sample; scaled so the peak is `target` (returns the gain; silence left alone) | |
| `FadeIn`, `FadeOut`, `FramesFor` | `function FadeIn(ref Sound s, unsigned long frames)` | straight fades over the first or last `frames` frames (the last frame of a fade-out is silent); frames in a length of seconds | |
| `MixInto`, `Mix` | `function MixInto(ref Sound dst, Sound src, float gain = 1.0, unsigned long at = 0) -> bool`; `function Mix(List<Sound> sounds, float[] gains, ref Sound out) -> bool` | adds a sound times a gain from a frame on (growing `dst`); all of them added and clipped | false when rates or channels differ |
| `Resample`, `Interpolation`, `SampleAt` | `function Resample(Sound s, int rate, Interpolation how = Interpolation.Linear) -> Sound`; `enum Interpolation { Linear, Cubic }` | another sample rate: frame k at k * from / to, frames * to / from of them; both keep constants, linear keeps straight lines between the ends, cubic inside. No low-pass first, so lowering the rate a lot can alias. `SampleAt` is the linear step (the engine's mixer uses it) | rates below 1 panic |
| `AudioError`, `Describe` | `enum AudioError { Invalid(int code, string_view reason) }` | "reason (code N)" | |
| `DecodeWav`, `WavAudio`, `Limits`, `DefaultLimits`, `EmptyWavAudio`, `Message`, `ImaStep`, `ImaIndexAdjust`, the `E_`, `W_` and encoding constants | `function DecodeWav(unsigned char[] d, Limits L, ref WavAudio out) -> int` | the engine's reader with its own limits, encoding, bit depth and warnings (what `wav_c.okay` gives C) | an error code |

```okayscript run
import okay.audio

var s = audio.Silence(8000, 1, 4)
s.samples[1] = 0.5
s.samples[2] = -1.0
string wav = audio.WriteWav(s)
try {
    var back = try audio.ReadWav(wav.AsStr())
    var up = audio.Resample(back, 16000)
    print($"{wav.Length()} bytes, {up.Frames()} frames at {up.sampleRate} Hz: {up.At(1, 0)} {up.At(3, 0)}")
    var stereo = audio.ToStereo(up)
    audio.Gain(ref stereo, 2.0)
    print($"clipped {audio.Clip(ref stereo)}, peak {audio.Peak(stereo)}")
    var bad = try audio.ReadWav("RIFF")
} catch (audio.AudioError e) {
    print(audio.Describe(e))
}
```

```output
52 bytes, 8 frames at 16000 Hz: 0.25 -0.25
clipped 2, peak 1.0
not a RIFF/WAVE file (code 1)
```

## okay.audio.flac

File: `okayscript/okay/audio/flac.okay`; `import okay.audio.flac`. **Implemented** on all three targets (test
`run/audio_flac`). FLAC files (RFC 9639, native FLAC, not FLAC in Ogg) to an `audio.Sound`: the engine's decoder,
moved here from the engine port `engine/audio/flac.okay` with its frame CRCs (the engine keeps only its C interface
`flac_c.okay`; `flac_compare` still checks it against the engine's C++). A frame whose header or CRC does not match is
skipped, as the engine does.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `ReadFlac` | `function ReadFlac(string_view bytes) -> audio.Sound throws audio.AudioError` | the whole file | `audio.AudioError` with this module's code and text |
| `DecodeFlac` | `function DecodeFlac(unsigned char[] data, ref audio.Sound out) -> int` | the same with a slice and an error code | an error code |
| `FlacStream` | `struct FlacStream`: `Open(own List<unsigned char>) -> int`, `Read(float[] dst, unsigned long maxFrames) -> unsigned long`, `Seek(long frame) -> bool`, `SampleRate()`, `Channels()`, `TotalFrames()`, `IsOpen()` | reading a piece at a time, and seeking | |
| `Crc8`, `Crc16` | `function Crc8(unsigned char[] bytes, unsigned int crc = 0) -> unsigned int` | FLAC's frame-header CRC-8 (polynomial 0x07) and frame CRC-16 (0x8005) | |
| `Message`, `OK`, `E_NO_DATA` ... `E_NOT_READABLE` | `function Message(int code) -> string_view` | the error codes' texts | |

```okayscript run
import okay.audio
import okay.audio.flac

unsigned char[6] head = [0xFF, 0xF8, 0x60, 0x08, 0x00, 0x03]
print($"{flac.Crc8(head):x}")
try {
    var s = try flac.ReadFlac("fLaC")
} catch (audio.AudioError e) {
    print(audio.Describe(e))
}
```

```output
b2
truncated FLAC metadata (code 3)
```

## okay.cbor

File: `okayscript/okay/cbor.okay`; `import okay.cbor`. **Implemented** on all three targets (test `run/cbor_basic`).
CBOR (RFC 8949) to and from `dynamic` values ([okay.dynamic](#okaydynamic)), in the same shape as
[okay.toml](#okaytoml). Bytes are held in a `string`, which may hold any bytes. Reading takes every major type in
definite and indefinite lengths. Where CBOR has more than `dynamic` holds, these are the choices:

- Integers outside a `long` (up to 2^64 - 1, down to -2^64) become the nearest `double`, as `FromUnsigned` does.
- Byte strings become text holding the bytes (`dynamic` has no kind for bytes). `Write` writes text that is valid UTF-8
  as a text string and other text as a byte string, so bytes that are not UTF-8 come back as they were. A byte string
  that holds valid UTF-8 comes back as a text string.
- Tags 2 and 3 (bignums) are read as the number: a `long` when it fits, else the nearest `double`, and a `ReadError`
  when even a double cannot hold it. Every other tag is dropped and its content kept: `1(1363896240)` reads as
  `1363896240`.
- `undefined` reads as null. Other simple values (0 to 19, 32 to 255) are a `ReadError`.
- Map keys must be text, bytes, or integers that fit a `long`. Integers become their decimal digits (`1` becomes
  `"1"`). Any other key is a `ReadError`, and so is a key given twice once that change is made.
- Text strings, and each chunk of an indefinite one, must be valid UTF-8.

Everything the RFC calls not well-formed is a `ReadError` with the byte offset. That covers additional information 28
to 30, an indefinite integer or tag, a two-byte simple value below 32, a stray break, wrong chunks, cut-short bytes,
and bytes left after the item. Against hostile input, a length or count larger than the bytes left is refused before
anything is made from it. Arrays, maps and tags nest at most `kMaxDepth` (512) deep, and no input makes `Read` panic.
`Write` gives RFC 8949 section 4.2.1's core deterministic encoding, all of it:

- Every head (the bytes that give an item's type and length) is in its shortest form.
- Only definite lengths are written.
- Map keys are sorted by the bytes of their encodings.
- Each float is written as the shortest of half, single and double that keeps its value. NaN is written as `f97e00`
  (so NaN payloads are not kept), and a whole-number double stays a float.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Read` | `function Read(string_view bytes) -> dynamic throws ReadError` | the one item in `bytes` | `ReadError` |
| `ReadError`, `Describe` | `enum ReadError { Invalid(unsigned long offset, string_view reason) }` | "byte N: reason" | |
| `Write` | `function Write(dynamic value) -> string throws WriteError` | the value in the core deterministic encoding | `WriteError` |
| `WriteError`, `DescribeWriteError` | `enum WriteError { TooDeep }` | lists and maps nested more than 512 deep | |
| `kMaxDepth` | `const long kMaxDepth = 512` | the nesting limit for reading and writing | |

```okayscript run
import okay.cbor

dynamic save = DynamicMap()
save.Set("speed", FromDouble(1.5))
save.Set("level", FromLong(3))
save.Set("name", FromText("Ann"))
string bytes = cbor.Write(save) catch string("not written")
print(HexEncode(bytes.AsStr()))
print(cbor.Read(bytes.AsStr()) catch dynamic())
try {
    dynamic bad = try cbor.Read("a")
} catch (cbor.ReadError e) {
    print(cbor.Describe(e))
}
```

```output
a3646e616d6563416e6e656c6576656c03657370656564f93e00
{"name":"Ann","level":3,"speed":1.5}
byte 0: a string length larger than the bytes left
```

## okay.msgpack

File: `okayscript/okay/msgpack.okay`; `import okay.msgpack`. **Implemented** on all three targets (test
`run/msgpack_basic`). MessagePack (the specification's `spec.md`) to and from `dynamic` values, in the same shape as
[okay.cbor](#okaycbor). Reading takes every format, with these choices:

- A uint 64 above a `long`'s range becomes the nearest `double`.
- A `bin` becomes text holding the bytes. `Write` writes text that is valid UTF-8 as a `str` and other text as a
  `bin`, so the bytes come back as they were.
- A `str` must be valid UTF-8.
- Map keys must be a `str`, a `bin`, or an integer that fits a `long`. Integers become their decimal digits. Any other
  key is a `ReadError`, and so is a key given twice once that change is made.
- The extension types (`fixext`, `ext 8/16/32`, the timestamp, type -1, among them) are a `ReadError`: an
  extension's bytes mean what its type number says, and `dynamic` has no kind that keeps both.
- `0xC1`, which the specification never uses, is a `ReadError`.

The limits are the same as okay.cbor's: lengths larger than the bytes left are refused first, nesting is at most 512
deep, bytes after the value are an error, and no input makes `Read` panic. `Write` uses the format with the fewest
bytes for each value:

- A `long` takes the smallest fixint, int or uint format that holds it.
- A double takes float 32 when a float holds it exactly, else float 64. NaN is written as `ca7fc00000`.
- Text takes `fixstr`, `str 8/16/32`, or `bin 8/16/32`.
- Lists and maps take the smallest array and map formats. Map keys keep their order.

| Name | Signature | What it does | Fails |
|---|---|---|---|
| `Read` | `function Read(string_view bytes) -> dynamic throws ReadError` | the one value in `bytes` | `ReadError` |
| `ReadError`, `Describe` | `enum ReadError { Invalid(unsigned long offset, string_view reason) }` | "byte N: reason" | |
| `Write` | `function Write(dynamic value) -> string throws WriteError` | the value, each part in its smallest format | `WriteError` |
| `WriteError`, `DescribeWriteError` | `enum WriteError { TooDeep, TooLong }` | nested more than 512 deep; text, a list or a map of more than 2^32 - 1 bytes or items | |
| `kMaxDepth` | `const long kMaxDepth = 512` | the nesting limit for reading and writing | |

```okayscript run
import okay.msgpack

dynamic tags = DynamicList()
tags.Push(FromText("ok"))
dynamic d = DynamicMap()
d.Set("id", FromLong(300))
d.Set("tags", tags)
string bytes = msgpack.Write(d) catch string("not written")
print(HexEncode(bytes.AsStr()))
print(msgpack.Read(bytes.AsStr()) catch dynamic())
try {
    dynamic bad = try msgpack.Read("ab")
} catch (msgpack.ReadError e) {
    print(msgpack.Describe(e))
}
```

```output
82a26964cd012ca47461677391a26f6b
{"id":300,"tags":["ok"]}
byte 1: bytes after the end of the value
```
## Not in the library

Planned or missing; none of these exist today (the design note's section 8 lists the planned modules):

- Windows on macOS, Wayland, a local X server through its Unix socket, notifications, a system tray icon, printing,
  drag and drop and accessibility for okay.window (the capability tracker's section 2).
- TLS (encrypted connections; encryption stays with libsodium), so no https in okay.http;
  reading mail (POP3, IMAP); kerning and embedded fonts in okay.pdf; HTTP/2 and HTTP/3; gzip or deflate bodies in okay.http (okay.compress decodes them; okay.http does not ask for them yet)
- Time zones on Windows: okay.zone reads the TZif files Linux and other POSIX systems keep; Windows keeps its zones in
  the registry, which nothing reads yet, so there only a TZ variable holding a POSIX rule works. No time-zone database
  is bundled anywhere (rule 19a). Also not there: leap-second zone files (the `right/` zones), local names of months
  and weekdays (English only), and reading `%z`/`%Z` back in `ParseFormat`.
- In okay.regex: back-references and look-arounds (no linear-time matcher can do them), named groups, flags such as
  case-insensitive matching, and Unicode classes (rule 19a).
- File permissions, symbolic links, file locks.
- Signals sent to this program (SIGINT, SIGTERM; Ctrl+C on Windows): it cannot learn that one came, so it cannot
  clean up first. A safe design needs more than the library has: on Linux a handler that returns needs a restorer
  (an `rt_sigreturn` stub written as machine code) or, with signalfd, the signals blocked in every thread from the
  start and unblocked again in every started program before execve; on Windows SetConsoleCtrlHandler calls back into
  the program on a thread of its own with the Microsoft x64 convention, which needs an adapter the compiler does not
  make yet. A started program can be asked to stop (`process.Process.Stop`).
- A DTD in an XML document, XML namespaces, and other encodings than UTF-8 (okay.xml reads and writes UTF-8 documents
  without a DTD; okay.csv, okay.ini and okay.toml read and write).
- Formatting with numbered placeholders (`"{0} items"`) at run time: use interpolation, `$"{n} items"`, which is
  worked out while compiling ([Language Reference](Language-Reference#interpolated-strings)), or named placeholders
  filled at run time with [okay.locale](#okaylocale)'s `Fill` (`"{count} items"`).
- The rest of CLDR in okay.locale (it has plural rules, number marks, month and day names and the medium date pattern):
  sorting by language (collation), calendars other than the gregorian, time-zone names, currencies, units, other date
  and time patterns (full, long, short, times, day periods), stand-alone and narrow names, local digits, compact and
  scientific numbers, likely subtags and locale aliases, the locales below "modern" coverage (the generator can add
  them); and RFC 5646's grandfathered tags (from the IANA registry).
- Compression formats other than DEFLATE, zlib and gzip (Brotli, LZMA, Zstandard, bzip2), streaming (piece by piece)
  compression, ZIP encryption, and converting ZIP names in IBM code page 437 (it would need the code page's table).
- In okay.image: writing GIF or JPEG; JPEG with arithmetic coding, lossless, hierarchical, 12-bit or CMYK/YCCK; GIF's
  loop count and background colour; other formats (WebP, TIFF...), PNG text and colour-space chunks (passed over), writing 16-bit or
  paletted PNG, run-length BMP and the OS/2 BMP header, paletted BMP or TGA writing, turning by other angles than quarter
  turns, and colour spaces or gamma (pixels are bytes as stored).
- In okay.audio: other sound formats (Ogg Vorbis, MP3, FLAC writing, FLAC in Ogg), WAVE_FORMAT_EXTENSIBLE writing,
  a windowed-sinc resampler and a low-pass before lowering the rate, and effects (filters, reverb: the engine's own are
  in `okayscript/engine/audio/`).
- UTM coordinates in okay.geo (the Krüger series): not written yet.
- In okay.unicode.chars and okay.unicode.normal (the Unicode tables are there, UCD 18.0.0): collation (sorting by the
  Unicode Collation Algorithm, UTS #10, and its DUCET table), text segmentation (UAX #29: grapheme clusters, word and
  sentence boundaries; ToTitle uses a simple word rule), line breaking (UAX #14), the bidirectional algorithm (UAX #9),
  scripts and blocks (Script, Script_Extensions, Blocks.txt), East Asian Width from the UCD (okay.unicode's CellWidth
  keeps the engine's ranges), character names (Name, NamesList), numeric values (Numeric_Value: the digit 7 of
  another script as the number 7), the other binary properties (Alphabetic, Emoji, ID_Start/ID_Continue for
  identifiers and the like), the normalization quick-check properties (NFC_QC...; IsNormalized normalizes and
  compares, after a one-pass check of its own), and case mapping tailored for other languages than Turkish, Azeri and
  Lithuanian.

## Names kept for now

Status: **Implemented** under these names; **the owner decides** whether they are renamed.

The type names changed on 2026-12-04 (`i64` is now `long`, `f64` `double`, `str` `string_view`, and so on), but
function, method and constant names that contain an old type name were **not** renamed in that change. They work
exactly as described on this page, under these names, until the owner decides:

| Kept name | Where | The type it is about |
|---|---|---|
| `ParseI64`, `ParseF64`, `ParseF64Status`, `ParseF32Status` | okay.text | `long`, `double`, `float` |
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

- `okayscript/okay/log.okay` fields (2026-12-12): RFC 8259 section 7 (string escaping, through okay.json's
  `AppendQuoted`); the plain `key=value` form is our own design.
- `okayscript/okay/cache.okay` (okay.cache): our own design (an LRU list over okay.collections' Map, with expiry).
- `okayscript/okay/metrics.okay` (okay.metrics): the Prometheus text exposition format 0.0.4 (its public description:
  HELP and TYPE lines, sample lines, label value and help text escaping, histogram buckets, +Inf, NaN); the health
  registry is our own design.
- `okayscript/okay/jobs.okay` (okay.jobs): the POSIX crontab description (XCU "crontab", the five fields and the rule
  for the two day fields); the job queue and scheduler are our own design.
- `okayscript/okay/core.okay`, `mem.okay`, `collections.okay`, `text.okay`, `dynamic.okay`, `json.okay`, `binary.okay`,
  `math.okay`, `meta.okay`, `time.okay`, `zone.okay`, `unicode.okay`, `unicode/chars.okay`, `unicode/normal.okay` (with the generated `unicode/chartables.okay` and
  `unicode/normaltables.okay`, `scripts/gen_unicode_tables.py`), `checksum.okay`, `base64.okay`, `csv.okay`, `image.okay`, `audio.okay`, `audio/flac.okay`, `pdf.okay`, `mime.okay`, `smtp.okay`, `ini.okay`, `toml.okay`, `cbor.okay` (RFC 8949), `msgpack.okay` (MessagePack spec.md), `log.okay`, `os.okay`, `fs.okay`, `io.okay`,
  `sync.okay`, `thread.okay`, `os/cmdline.okay`, `os/linux.okay`, `os/windows.okay`, `geo.okay`, `locale.okay`, `locale/formats.okay`, `locale/data.okay` (generated), `config.okay`: every public name, its comment
  and its code.
- `okayscript/okay/compress.okay` (RFC 1950, 1951, 1952), `archive.okay`, `zip.okay` (PKWARE APPNOTE.TXT 6.3.x),
  `tar.okay` (POSIX.1-1988 ustar, POSIX.1-2001 pax); tests `compress_roundtrip`, `zip_archive`, `tar_archive`.
- `okayscript/okay/locale/data.okay` (generated by `scripts/gen_cldr_tables.py` from CLDR 49's core.zip; UTS #35 parts 1, 3
  and 4); tests `locale_basic`, `locale_cldr`, `locale_cldr_plurals` (every plural rule sample of CLDR 49).
- `okayscript/okay/geometry.okay` (shoelace formula, even-odd rule, Douglas & Peucker 1973, Visvalingam & Whyatt 1993,
  Sutherland & Hodgman 1974, Liang & Barsky 1984, the OSM wiki's multipolygon description) and
  `okayscript/okay/spatial.okay` (Guttman 1984, Leutenegger, Lopez & Edgington 1997, Hjaltason & Samet 1999, the
  public geohash description); tests `run/geometry_*` and `run/spatial_*`.
- `okayscript/okay/xml.okay`'s pull reader (2026-12-12): its code and comments; XML 1.0 (Fifth Edition) for the events
  it gives (sections 2.4 to 2.8, 3.1, 4.1) and RFC 3629 for checking pieces as UTF-8; tests `run/xml_pull_events`,
  `xml_pull_errors`, `xml_pull_pieces`, `xml_pull_osm`, `xml_pull_file`.
- `okayscript/native/src/Check.cpp`: `print`, `panic`, `SizeOf`, `NeedsCleanup`, `Hash`, `Equal`, `CheckIndex`,
  `CleanupAt`, `CleanupAndFree`, the `math.` intrinsics, the `string_view` methods and `okay.arch.linux_x64`;
  `okayscript/native/src/Target.cpp` (the system-call table).
- Design: `docs/scripting/okayscript_systems_design.md` sections 8, 22, 24 (okay.math), 28 (okay.os, okay.fs), 30
  (okay.sync, okay.thread), 35 (IoError), 43 (`float` math), 62 (okay.dynamic), 67 (okay.meta), 68 (okay.json,
  okay.binary).
- `okayscript/okay/protobuf.okay`: written from the Protocol Buffers documentation, "Encoding" (wire format).
- `okayscript/okay/tiles.okay`: written from the EPSG:3857 definition, the OpenStreetMap wiki "Slippy map tilenames"
  and the Bing Maps "Tile System" article (quadkeys).
- `okayscript/okay/mvt.okay`: written from the Mapbox Vector Tile Specification, version 2.1.
- `okayscript/okay/osm.okay`: written from the OpenStreetMap wiki page "PBF Format" (fileformat.proto and
  osmformat.proto field numbers, framing, limits, features, coordinates).
- Tests: `okayscript/native/tests/run/` (`string_basic`, `list_basic`, `map_basic`, `std_math`, `fs_files`, `os_*`,
  `thread_*`, `io_buffered`, `fs_seek`, `parse_f64_exact`, `dynamic_*`, `json_fields`, `json_rfc`, `json_fuzz`, `binary_fields`, `time_dates`, `time_calendar`, `time_zone`), `okayscript/native/tests/math/` (the comparison with the C library).
- `okayscript/okay/jwt.okay`: written from RFC 7519 (JWT), RFC 7515 (JWS, sections 2, 4.1, 5 and 7.1, appendix A.1)
  and RFC 4648 section 5; tests `run/jwt_rfc`, `run/jwt_checks`.
- `okayscript/okay/supabase.okay`: written from the PostgREST API documentation ("Tables and Views", "Pagination and
  Count", "Preferences", "URL Grammar"), the Supabase Auth (GoTrue) API documentation and RFC 3986; tests
  `run/supabase_query`, `run/supabase_client`.
