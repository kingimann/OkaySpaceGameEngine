# Native Library Interoperability

OkayScript code can be linked into C and C++ programs, and can call C functions they provide. `export "C"` makes an
OkayScript function callable from C under its own name; `extern "C"` declares a C function that OkayScript calls.
`okayscript build file.okay --emit obj` writes a relocatable object file (`.o`) that the system's C++ compiler links
into a program or a shared library. Only plain data crosses the boundary (numbers, bools, pointers and structs of
them, and C function pointers), with the target's C calling convention. This page shows how, per target, and lists
what is refused.

This is how the project moves engine code from C++ to OkayScript one piece at a time: each port is linked into a C++
test program next to the C++ original and compared on the same inputs (see the end of this page).

## Contents

- [Status per target](#status-per-target)
- [export "C": C calls OkayScript](#export-c-c-calls-okayscript)
- [export "C" lists: a C interface written once](#export-c-lists-a-c-interface-written-once)
- [Building an object and linking it](#building-an-object-and-linking-it)
- [extern "C": OkayScript calls C](#extern-c-okayscript-calls-c)
- [Types that can cross](#types-that-can-cross)
- [Strings, arrays and memory across the boundary](#strings-arrays-and-memory-across-the-boundary)
- [C function pointers and callbacks](#c-function-pointers-and-callbacks)
- [C functions with ...](#c-functions-with-)
- [Errors across the boundary](#errors-across-the-boundary)
- [The OkayScript runtime inside a C++ program](#the-okayscript-runtime-inside-a-c-program)
- [Calling conventions](#calling-conventions)
- [C++ exceptions, debuggers and unwind tables](#c-exceptions-debuggers-and-unwind-tables)
- [Shared libraries](#shared-libraries)
- [What is refused](#what-is-refused)
- [Repository tests that run C++ pairs](#repository-tests-that-run-c-pairs)
- [Not done yet](#not-done-yet)
- [Sources](#sources)

## Status per target

| | linux-x64 | linux-arm64 | windows-x64 |
|---|---|---|---|
| `--emit obj` (an object for C/C++) | **Implemented**: ELF object, System V AMD64 convention | **Implemented**: ELF object, AAPCS64 convention | **Implemented**: COFF object for MinGW, Microsoft x64 convention |
| `export "C"` in an executable | **Implemented** (OkayScript calls it with the C convention) | refused (OS2040) | refused (OS2040) |
| `extern "C"` in an executable | refused (OS2040) in the program's own files; the standard library's are the C library's in a hosted program (one that imports okay.dylib) | refused | refused |
| linked and run by the tests | g++ and the system linker, natively | our ARM64 simulator, with okay-cc compiling the C++ side; real ARM64 in the `okaycodegen-run` workflow | linked with MinGW's g++ here; run on Linux through stand-ins of kernel32; real Windows in the `okaycodegen-run` workflow (**unverified** here) |
| shared library (`.so`) | **Implemented** (`g++ -shared`) | objects are position-independent; an AArch64 shared library was **not linked** here | DLL: not tried |

## export "C": C calls OkayScript

**Status: Implemented** (linux-x64 objects and executables; linux-arm64 and windows-x64 objects).

`export "C"` before a function gives it a C symbol: its own name (not `module.name`), and the target's C calling
convention, also when OkayScript code calls it. In an object only `export "C"` functions are global symbols; everything
else (the program's other functions, the standard library, strings, module variables) is local, so two OkayScript
objects can be linked into one program without clashing.

On linux-x64 an `export "C"` function can also be part of an ordinary executable, so this file runs here as a
program, and is the same file that is built as an object in the next section:

```okayscript run
struct Vec2 {
    public double x
    public double y
}

struct Box2 {
    public Vec2 min
    public Vec2 max
}

export "C" function okay_box_area(Box2 b) -> double {
    return (b.max.x - b.min.x) * (b.max.y - b.min.y)
}

export "C" function okay_box_center(Box2 b) -> Vec2 {
    return Vec2 { x = (b.min.x + b.max.x) / 2.0, y = (b.min.y + b.max.y) / 2.0 }
}

// sums n numbers at `values`; C passes a pointer and a count (an OkayScript slice cannot cross)
export "C" function okay_sum(ptr<long> values, unsigned long n) -> long {
    long total = 0
    unsafe {
        for (unsigned long i = 0; i < n; i++) {
            total += values[i]
        }
    }
    return total
}

// calls a function C gives it, once per number
export "C" function okay_map_sum(ptr<long> values, unsigned long n, extern "C" (long) => long f) -> long {
    long total = 0
    unsafe {
        for (unsigned long i = 0; i < n; i++) {
            total += f(values[i])
        }
    }
    return total
}

Box2 b = Box2 { min = Vec2 { x = 1.0, y = 1.0 }, max = Vec2 { x = 4.0, y = 3.0 } }
print(okay_box_area(b))
print(okay_box_center(b).x)
long[4] v = [1, 2, 3, 4]
unsafe {
    print(okay_sum(&v[0], 4))
}
```

```output
6.0
2.5
10
```

In an object, `main` is an ordinary local function (the C++ program owns `main`); it may be left out.

## export "C" lists: a C interface written once

**Status: Implemented** (round E8, 2026-12-05; native compiler, linux-x64 objects and executables, linux-arm64 and
windows-x64 objects).

A list makes one C function per entry from functions and methods of the module, with the name prefix written once.
`export "C" "okay_vec3_" { add = Vec3.Plus, dot = Dot }` makes `okay_vec3_add` and `okay_vec3_dot`. Each made
function is an `export "C"` function as if written by hand, checked the same way, and it calls its target with C's
parameters:

| In the target | In C | What the made function does |
|---|---|---|
| a method's `this` (or `own this`) | the struct, by value, first | calls the method on it |
| a method's `ref this` | a pointer to the struct (`T*`), first | a null pointer is a panic; else calls the method on what it points at |
| a plain or `own` parameter of a type that can cross | the same type | passes it |
| a `ref` parameter | a pointer (`T*`) | a null pointer is a panic; else lends what it points at |
| a slice `T[]` | a pointer and an `unsigned long` count (`const T*`, `uint64_t`) | a null pointer with a count above 0 is a panic; else the slice of those items, every index of it checked |
| the result | the same type | returns it |

So the code behind the C interface is ordinary safe OkayScript: slices and `ref` instead of pointers, with the
`unsafe` part (making a slice or a place from what C gives) written once, in the compiler, with its checks. A panic
names the made function and the parameter (`panic: okay_t_bump: \`n\` is a null pointer`). Default argument values do
not apply: C passes every parameter.

```okayscript run
struct Counter {
    public long total
    public long steps

    public function Add(ref this, long by) {
        total += by
        steps += 1
    }
    public function Average(this) -> long { return if (steps == 0) 0 else total / steps }
}

function Sum(long[] items) -> long {
    long t = 0
    foreach (x in items) {
        t += x
    }
    return t
}

// okay_counter_add(Counter* c, int64_t by), okay_counter_average(Counter c),
// okay_counter_sum(const int64_t* items, uint64_t count)
export "C" "okay_counter_" {
    add = Counter.Add
    average = Counter.Average
    sum = Sum
}

// OkayScript can call them too, the way C does (linux-x64 executables only)
Counter c = Counter(0, 0)
long[3] v = [4, 8, 15]
unsafe {
    okay_counter_add(&c, 10)
    okay_counter_add(&c, 20)
    print(okay_counter_average(c))
    print(okay_counter_sum(&v[0], 3))
}
```

```output
15
27
```

The entries are separated by new lines or commas. A target must be a function or method of the list's own module
(OS2180: write a function that calls another module's, and list it), not generic, not a constructor or destructor,
not a C function already, not one that throws or has a `ref` or slice result (OS2181); the types are checked as for any
`export "C"` function (OS2041, shown at the entry). The engine ports `engine/math/vec3.okay` (in `vec3_c.okay`), `bounds.okay`,
`noise.okay` and `engine/core/rng.okay`, `utf8.okay`, `base64.okay`, `checksum.okay` write their C interface this way.

```okayscript error=OS2181
enum E { Bad }
function Get(long x) -> long throws E {
    if (x < 0) { throw E.Bad }
    return x
}
export "C" "okay_" {
    get = Get
}
```

```text
main.okay:7:11: error OS2181: `okay_get = Get`: `Get` throws E, which C cannot see (export a function that catches it and returns a number)
        get = Get
              ^
```

The made functions are the same code as wrappers written by hand with the same checks: `tests/same_code/export_list`
(methods by value and through a pointer, a `ref` parameter, a slice) compiles to the same `--release --ir` on all
three targets as `export_list.ref.okay`, and `tests/same_code/safe_forms` shows a slice walked with `foreach` behind a
list the same code as a pointer loop in an `unsafe` function behind a hand-written wrapper. The added cost is the null
checks, one or two compares per pointer per call.

## Building an object and linking it

**Status: Implemented.**

```text
okayscript build geometry.okay --emit obj -o geometry.o                          linux-x64 (default on Linux)
okayscript build geometry.okay --emit obj --target linux-arm64 -o geometry.o     AArch64 ELF object
okayscript build geometry.okay --emit obj --target windows-x64 -o geometry.o     COFF object for MinGW
```

The C++ side declares the same functions and structs. Struct layouts match C's (fields in order, each aligned to its
size), so `struct Vec2 { double x, y; }` is the OkayScript `Vec2`. Writing `@c_layout` before such a struct (design
note 122, [Attributes](Language-Reference#attributes)) makes the compiler check it: every field must be a C type
(numbers, `bool`, plain enums, pointers, C function pointers, arrays of those, other `@c_layout` structs), otherwise
OS2130 names the field. It is not required yet; it keeps the promise if other structs are ever reordered:

```cpp
// host.cpp
#include <cstdint>
#include <cstdio>

struct Vec2 { double x, y; };
struct Box2 { Vec2 min, max; };

extern "C" double okay_box_area(Box2 b);
extern "C" Vec2 okay_box_center(Box2 b);
extern "C" int64_t okay_sum(const int64_t* values, uint64_t n);
extern "C" int64_t okay_map_sum(const int64_t* values, uint64_t n, int64_t (*f)(int64_t));

static int64_t square(int64_t x) { return x * x; }

int main() {
    Box2 b{{0.0, 0.0}, {2.0, 5.0}};
    Vec2 c = okay_box_center(b);
    std::printf("area %g, center %g %g\n", okay_box_area(b), c.x, c.y);
    int64_t v[5] = {1, 2, 3, 4, 5};
    std::printf("sum %lld, squares %lld\n", (long long)okay_sum(v, 5), (long long)okay_map_sum(v, 5, square));
    return 0;
}
```

```text
$ okayscript build geometry.okay --emit obj -o geometry.o
$ g++ -std=c++17 -O2 host.cpp geometry.o -o host
$ ./host
area 10, center 1 2.5
sum 15, squares 55
```

That run was done by hand for this page (linux-x64, g++ and the system linker, 2026-12-04); the wiki checker builds
and runs only the OkayScript side. The same pair also linked as a shared library (below). For Windows, the object
built with `--target windows-x64` links with `x86_64-w64-mingw32-g++ -static host.cpp geometry.o`; that program was
linked here but not run (there is no Windows machine here).

## extern "C": OkayScript calls C

**Status: Implemented** in objects (all three targets). Refused in executables (OS2040).

`extern "C"` declares C functions that the C or C++ program defines; they have no body. Several go in one block
(`extern "C" { ... }`), or one per line (`extern "C" function f(int x) -> int`). Only `"C"` is accepted (OS2040 for anything
else). **Calling one needs `unsafe`** (OS2009): C's code is not checked.

Because an executable made by `okayscript build` links no C library, an `extern "C"` declaration is refused there:

```okayscript error=OS2040
module main

extern "C" {
    function host_random(long below) -> long
}

function main() {
    unsafe {
        print(host_random(6))
    }
}
```

```text
main.okay:4:14: error OS2040: `extern "C"` functions are linked in by a C or C++ program: build an object with `--emit obj`
        function host_random(long below) -> long
                 ^
```

So the OkayScript side of a program that calls C is built as an object file (`--emit obj`; the wiki checker builds it
that way too) and linked by the C++ program. Here is a complete pair, linked and run by hand for this page (linux-x64,
2026-12-04). The OkayScript side calls three C functions (one of them the C
library's `printf`), parses text with a [typed error](Functions-and-Control-Flow) and turns the error into a number
for C:

```okayscript obj
module plugin

extern "C" {
    function host_log(ptr<unsigned char> text, unsigned long length)
    function host_random(long below) -> long
    function printf(ptr<unsigned char> format, ...) -> int
}

enum ParseError { Empty, NotANumber }

function ParseCount(string_view s) -> long throws ParseError {
    if (s.length == 0) {
        throw ParseError.Empty
    }
    long n = 0
    if (!ParseI64(s, ref n)) {
        throw ParseError.NotANumber
    }
    return n
}

function Log(string_view s) {
    unsafe {
        host_log(s.Data(), s.Length())
    }
}

// C cannot see an OkayScript error: catch it here and give C a number.
// 0 when it worked (the result in *out), 1 for Empty, 2 for NotANumber.
export "C" function okay_roll(ptr<unsigned char> text, unsigned long length, ptr<long> out) -> int {
    string s = string("")
    unsafe {
        s.AppendBytes(text, length)
    }
    try {
        long count = try ParseCount(s.AsStr())
        long total = 0
        for (long i = 0; i < count; i++) {
            unsafe {
                total += host_random(6) + 1
            }
        }
        unsafe {
            *out = total
        }
        Log("rolled")
        return 0
    } catch (ParseError e) {
        match (e) {
            Empty => return 1
            NotANumber => return 2
        }
    }
}

export "C" function okay_report(int code, double ratio) {
    string format = string("code %d, ratio %.2f\n")
    format.PushByte(0)
    unsafe {
        printf(format.AsStr().Data(), code, ratio)
    }
}
```

```cpp
// game.cpp
#include <cstdint>
#include <cstdio>
#include <cstring>

extern "C" int32_t okay_roll(const char* text, uint64_t length, int64_t* out);
extern "C" void okay_report(int32_t code, double ratio);

extern "C" void host_log(const char* text, uint64_t length) {
    std::printf("[log] %.*s\n", (int)length, text);
}

static uint64_t state = 7;
extern "C" int64_t host_random(int64_t below) {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (int64_t)((state >> 33) % (uint64_t)below);
}

int main() {
    const char* inputs[] = {"3", "", "x"};
    for (const char* in : inputs) {
        int64_t total = -1;
        int32_t code = okay_roll(in, std::strlen(in), &total);
        std::printf("'%s' -> code %d, total %lld\n", in, code, (long long)total);
    }
    std::fflush(stdout);
    okay_report(2, 0.25);
    return 0;
}
```

```text
$ okayscript build plugin.okay --emit obj -o plugin.o
$ g++ -std=c++17 -O2 game.cpp plugin.o -o game
$ ./game
[log] rolled
'3' -> code 0, total 13
'' -> code 1, total -1
'x' -> code 2, total -1
code 2, ratio 0.25
```

The repository test that runs the same kind of pair on every run of the test suite is
`okayscript/native/tests/interop/typed_errors.okay` with `typed_errors.cpp` (errors turned into values for C), and
`varargs.okay` with `varargs.cpp` (calls of a C function with `...`); see the list at the end.

## Types that can cross

**Status: Implemented.**

| OkayScript | C | Notes |
|---|---|---|
| `signed char`, `short`, `int`, `long` | `int8_t`, `int16_t`, `int32_t`, `int64_t` | narrow values are extended again on entry and after a call (the conventions leave upper bits undefined) |
| `unsigned char`, `unsigned short`, `unsigned int`, `unsigned long` | `uint8_t`, `uint16_t`, `uint32_t`, `uint64_t` | **`long` is 64-bit on every target**: on Windows it is C's `long long` / `int64_t`, not C's `long` (32-bit there) |
| `float`, `double` | `float`, `double` | |
| `bool` | `bool` | one byte |
| `ptr<T>` | `T*` | no checking at all |
| a struct of the above (arrays allowed **inside** a struct) | the same struct | C layout; passed and returned by value as the convention says (registers, or memory for large ones) |
| `extern "C" (T, U) => R` | `R (*)(T, U)` | a C function pointer; [below](#c-function-pointers-and-callbacks) |

Refused (OS2041): `string_view`, slices (an `export "C"` list passes a slice as a pointer and a count), `char` (pass an `unsigned int`), arrays as parameters, enums, `string`, `List` and other
values that need cleanup, class references ("C does not keep the object's count"), function values and lambdas
("a closure carries its captures"), and structs that hold any of these.

```okayscript error=OS2041
module main

export "C" function okay_length(string_view s) -> long {
    return s.Length() as long
}

function main() {
}
```

```text
main.okay:3:33: error OS2041: string_view cannot cross the C boundary: use numbers, bool, pointers, or structs of them (a string_view is ptr<unsigned char> and a length; a char is an unsigned int)
    export "C" function okay_length(string_view s) -> long {
                                    ^
```

## Strings, arrays and memory across the boundary

- **Text** crosses as a pointer and a byte count: `okay_f(ptr<unsigned char> text, unsigned long length)`. On the OkayScript side, make a
  `string` from it with `s.AppendBytes(text, length)` (unsafe), or give C a `string_view`'s bytes with `s.Data()` and
  `s.Length()`. OkayScript text is **not** followed by a 0 byte; for C functions that need one (`printf`), build a
  `string` and `PushByte(0)` as in the example above.
- **Arrays** cross as a pointer to the first element and a count (`&items[0]`, `items.length`). On the OkayScript
  side, a function that takes a slice and is listed in an `export "C"` list gets them as one checked slice (round E8);
  by hand, `p[0..n]` in `unsafe` code makes the slice.
- **Who frees what.** Memory from OkayScript's heap (`okay.mem`) must be freed by OkayScript, and memory from C's
  `malloc` by C. Each OkayScript object linked into a program carries its own copy of the standard library, including
  its own heap; two objects must not free each other's blocks either.
- A pointer C keeps after the call must point at memory that outlives it: never at an OkayScript local, a temporary
  `string`, or the inside of a `List` that may grow.

## C function pointers and callbacks

**Status: Implemented** on all three targets (design note section 41).

The type `extern "C" (T, U) => R` is the address of a function with the C calling convention (8 bytes).

- It is made **only** from the name of an `export "C"` or `extern "C"` function. A plain OkayScript function or a
  lambda cannot be one (OS2002: they use OkayScript's own convention and may carry captures).
- It can be a parameter or result of `export "C"`/`extern "C"` functions, a local, a struct field or a module variable
  (`extern "C" (double, int) => double saved = okay_scale_twice`).
- **Calling one needs `unsafe`** (OS2009). There is no null check: a null pointer from C crashes, as in C.
- Its parameters and result are numbers, bools, pointers or other C function pointers; structs are not done yet
  (OS2041). It has no zero value and no `==`.
- OkayScript closures cannot be given to C. The usual C pattern of a function plus a `void* user` pointer can be
  written by hand with an `export "C"` function and a `ptr<unsigned char>`.

```okayscript run
export "C" function okay_twice(long x) -> long {
    return x * 2
}

export "C" function okay_square(long x) -> long {
    return x * x
}

struct Step {
    public long bias
    public extern "C" (long) => long f
}

extern "C" (long) => long chosen = okay_square

function Apply(extern "C" (long) => long f, long x) -> long {
    unsafe {
        return f(x)
    }
}

print(Apply(okay_twice, 21))
var s = Step { bias = 100, f = okay_square }
unsafe {
    print(s.f(5) + s.bias)
    print(chosen(9))
}
```

```output
42
125
81
```

```okayscript error=OS2002
module main

function Plain(long x) -> long {
    return x + 1
}

function main() {
    extern "C" (long) => long f = Plain
}
```

```text
main.okay:8:35: error OS2002: expected extern "C" (long) => long, found (long) => long: only an `export "C"` or `extern "C"` function has a C address (design note 41)
        extern "C" (long) => long f = Plain
                                      ^
```

## C functions with ...

**Status: Implemented** (calls only; design note section 40).

An `extern "C"` declaration may end with `...` (`function printf(ptr<unsigned char> format, ...) -> int`). A call passes any number of
further arguments, with C's default argument promotions: a `float` goes as a `double`; a whole number, `bool` or
`char` narrower than 32 bits goes as an `int`; a whole-number literal as an `int` if it fits, else a `long`. Further
arguments may be numbers, bools, chars, plain enums and pointers; a struct, `string_view`, slice, class or closure is refused
(OS2040). Fewer arguments than the named parameters is OS2005. `...` on a function that is not `extern "C"` is OS2040.

Per target: linux-x64 puts further arguments where named ones of their type would go and sets `al` to the number of
vector registers used (System V); windows-x64 objects pass a `double` among the first four in both its xmm register
and the matching integer register (Microsoft x64); linux-arm64 passes them like named ones (the Linux AAPCS64 rule).
An OkayScript function cannot itself take `...` (there is no `va_list` in the language).

## Errors across the boundary

**Status: Implemented.**

An `export "C"` function **cannot throw** (OS2095): C cannot see an OkayScript error. Catch it inside and return a
number or a fallback value (`Div(a, b) catch -1`), as `okay_roll` does above. `extern "C"` declarations cannot throw
either.

```okayscript error=OS2095
module main

enum E { Bad }

export "C" function okay_get(long x) -> long throws E {
    if (x < 0) {
        throw E.Bad
    }
    return x
}

function main() {
}
```

```text
main.okay:5:53: error OS2095: `okay_get` cannot throw: an `export "C"` function is called by C, which cannot see an error of ours (return an error code instead: catch the error inside and return a number)
    export "C" function okay_get(long x) -> long throws E {
                                                        ^
```

**Panics** inside an object end the whole process (next section). There is no way for the host to catch one.

## The OkayScript runtime inside a C++ program

**Status: Implemented** on all three targets.

The standard library needs no C library and no start code, so it works inside the host's process:

- `print` writes straight to standard output with `write` (Linux) or `WriteFile` (Windows). C's `stdout` buffer is
  separate: call `fflush(stdout)` before calling OkayScript code that prints, or the lines come out in the wrong order.
- Module variables keep their values between calls.
- The heap is OkayScript's own (pages from `mmap` or `VirtualAlloc`).
- **A panic** writes `panic: <message>` and `  at <file>:<line>:<col>` (the failed check's own position; an object
  has no stack-trace table, so there is only one `at` line) to standard error and ends the **whole process** with exit
  code 70 (`exit_group` on Linux, `ExitProcess` on Windows). C++ destructors and `atexit` handlers do not run, and C's
  buffered output may be lost: flush before calling OkayScript. Built with `--panic-hook`, the object first calls the
  host's `okayscript_panic(message, messageLength, file, fileLength, line, column)` (the host logs it or writes a
  crash report; if it returns, the process ends as before). Recovering from a panic is not done.
- `os.Args()` is empty in an object on Linux (the host owns `main`).
- **Several OkayScript objects in one program** each have their own standard library and heap, unless they are built
  with `--shared-runtime` and linked with one `okayscript build --emit runtime` object: then they share one
  `okay.core`, one heap (memory may be allocated in one object and freed in another) and may import each other's
  modules. **Status: Implemented** (linux-x64; windows-x64 and linux-arm64 objects Experimental). How:
  [Compiler Commands and Options](Compiler-Commands-and-Options#one-runtime-for-several-objects---emit-runtime-and---shared-runtime).
  OkayEngine links its systems this way (`cmake/OkayScriptSystems.cmake`).
- **Threads** work in objects (design note 96): `spawn`, `okay.sync`, `threadlocal`, `okay.async` and `okay.net`, and
  the C or C++ program may call `export "C"` functions from several of its threads at once (the heap is locked in
  objects). The C library owns the threads there: Linux objects start threads with its `pthread_create`, and
  `threadlocal` variables are the platform's thread-local data (`.tdata`, `.tls$`). Only setting the thread pointer by
  hand is refused (OS2087). Details: [Multithreading and Async](Multithreading-and-Async#threads-in-objects-for-c-and-c).
- The leak report of class objects runs only at the end of an OkayScript `main`, so never in an object.

The repository test `okayscript/native/tests/interop/panic_in_host` checks the message and the exit code. Its
OkayScript side indexes past the end of an array; the expected standard error is:

```text
panic: index out of bounds (index 7, length 4)
  at interop/panic_in_host.okay:8:18
```

## Calling conventions

OkayScript functions use the project's own convention among themselves (System V-like inside every target). Only the
edge of an object uses the platform's C convention:

| Target | At the edge | Notes |
|---|---|---|
| linux-x64 | System V AMD64 ABI (3.2.3) | structs cut into eightbytes; float-only eightbytes in xmm registers, others in integer registers; structs over 16 bytes in memory; large results through a hidden pointer in rdi |
| windows-x64 objects | Microsoft x64 | arguments 1-4 in rcx, rdx, r8, r9 or xmm0-xmm3, the rest on the stack above 32 bytes of shadow space; structs of 1, 2, 4 or 8 bytes as integers, others by pointer to a copy; xmm6-xmm15 and rsi, rdi kept. An `export "C"` gets a small Microsoft x64 entry that calls the System V body. Kernel32 is called through MinGW's `__imp_` import pointers. |
| linux-arm64 objects | AAPCS64 | integers in x0-x7, floats in v0-v7; homogeneous float aggregates (1 to 4 floats of one type) in v registers; other structs over 16 bytes by reference; large results through x8 (a small stub per function); x18 never used |

These are the conventions g++, clang and MinGW use, so no attributes are needed on the C++ side.

## C++ exceptions, debuggers and unwind tables

**Status: Implemented** (objects on all three targets carry unwind tables).

Every object has unwind tables (`.eh_frame` on Linux, `.pdata`/`.xdata` on Windows), so a C++ exception thrown by a C++
function that OkayScript called can pass through OkayScript frames to a `catch` in C++, and debuggers and profilers can
walk the stack. OkayScript frames have no handler: an exception that passes through **does not run OkayScript
cleanups**, so heap blocks owned by those frames are not freed (as in C). Do not let exceptions cross OkayScript code
unless the program ends soon after. The repository test `interop/throw_through` throws through 4 to 9 OkayScript
frames and catches in `main`.

## Loading libraries while running

**Status:** linux-x64 programs: **Tested and functional** (2026-12-12, `tests/run/dylib_linux.okay`). Windows programs
and objects, and Linux x64 and ARM64 objects: **Experimental** (checked with the kernel32 stand-ins and our ARM64
simulator; not yet run on real Windows or ARM64). linux-arm64 programs: refused (OS2040: no C library to load with).

**Hosted linux-x64 programs.** A linux-x64 program that imports `okay.dylib` (directly or through a module such as
`okay.crypto`) is built *hosted*, chosen by the compiler, with no option: it is a dynamically linked ELF program whose
interpreter is `/lib64/ld-linux-x86-64.so.2`, which needs `libc.so.6` and `libdl.so.2` and starts through the C
library's own start (`__libc_start_main`), so `dlopen` works. Every other program stays static with no C library. In a
hosted program the standard library's `extern "C"` functions come from the C library (bound when the program loads), the
threads `spawn` starts are the C library's (`pthread_create`; the thread pointer of OkayScript's own blocks is GS's
base, as the C library owns FS), and the build constant `hosted` is true in `when` blocks. A program's own `extern "C"`
declarations are still refused (OS2040); load the library with `okay.dylib`. A hosted program (and a static one) may be stripped:
`strip --strip-all` leaves it working (every loaded byte is in a section, and the program header table sits right after
the ELF header, where strip keeps it; 2026-12-12). What a hosted program needs on the machine
that runs it: glibc on x86-64 (any distribution of the last decade). Not done: musl-based systems (Alpine), hosted
linux-arm64 programs, a stack-overflow panic on a hosted program's own threads (a thread that overflows its stack ends
the process with a plain SIGSEGV).

`okay.dylib` loads a DLL or `.so` while the program runs ([Standard Library Reference](Standard-Library-Reference#okaydylib)).
An address from `Library.Symbol` becomes a C function pointer with `as`, inside `unsafe` (nothing can check that the
code there takes these arguments): `addr as extern "C" (int) => long`. Converting is allowed from and to a pointer, an
`unsigned long` or a `long`, and between C function pointer types; outside `unsafe` it is OS2009, from any other type
OS2016. The call uses the target's C calling convention, as for any C function pointer.

COM-style objects (Direct3D, WASAPI) are a pointer to a table of method pointers: `mem.TableSlot(object, n)` gives
slot `n`, which is cast and called with the object as the first argument.

```okayscript obj
module loader
import okay.dylib as dylib

function Twice(string_view path, long x) -> long throws dylib.LibraryError {
    dylib.Library lib = try dylib.Open(path)
    long out = 0
    unsafe {
        var twice = (try lib.Symbol("plugin_twice")) as extern "C" (long) => long
        out = twice(x)
    }
    try lib.Close()
    return out
}

export "C" function okay_call_twice(long x) -> long {
    return Twice("libplugin.so", x) catch -1
}
```

## Shared libraries

**Status: Implemented** on linux-x64; linux-arm64 objects are position-independent but an AArch64 shared library was
not linked here; Windows DLLs were not tried.

OkayScript's ELF objects can be linked into a shared library with no extra option (no text relocations; references to
its own exported functions are local; the address of an outside C function is read from the GOT):

```text
$ g++ -shared -o libgeometry.so geometry.o
$ g++ -std=c++17 host.cpp -L. -lgeometry -Wl,-rpath,. -o host_shared
$ ./host_shared
area 10, center 1 2.5
sum 15, squares 55
```

(Run by hand for this page, linux-x64, with the `geometry` pair above.)

## What is refused

| Code | Refusal |
|---|---|
| OS2040 | `extern "C"` in an executable; `export "C"`/`extern "C"` in a linux-arm64 or windows-x64 executable; a language other than `"C"`; `extern`/`export` on a struct, constant or variable; a body on an `extern` function; a generic `export "C"` function; `...` outside `extern "C"`, or a struct, `string_view` or class as a `...` argument |
| OS2041 | a type that cannot cross (`string_view`, slice, `char`, array parameter, enum, class, function value, a struct holding them); a struct in a C function pointer's signature |
| OS2042 | one C name defined twice (in two modules of one program) |
| OS2002 | a plain function or lambda where a C function pointer is wanted |
| OS2009 | calling an `extern "C"` function or a C function pointer outside `unsafe` |
| OS2095 | an `export "C"` or `extern "C"` function that throws |
| OS2087 | `sys.SetThreadPointer` (or, on Linux, `sys.StartThread`/`sys.EndThread`) in an object: the C library owns the thread pointer |
| OS2180 | an `export "C"` list: a target that is not a function or method of the module, a prefix that is not the start of a C name, a list with no entries |
| OS2181 | an `export "C"` list: a generic target, a constructor or destructor, a C function, a target that throws, or one with a `ref` or slice result |

Not possible today: exporting a function with a `ref` or slice result, an `extern "C"` function in a script run by the
VM. Methods are exported with an `export "C"` list (round E8).

## Repository tests that run C++ pairs

`bash okayscript/native/tests/run_interop.sh build/okayscript` builds each `interop/NAME.okay` (and
`NAME_*.okay`) as an object, links it with `interop/NAME.cpp` (`g++ -std=c++17 -O2`, linker warnings fatal) and
compares the output with `NAME.out` (and `NAME.err`, `NAME.code`). With `NAME.runtime` the objects are built with
`--shared-runtime` and linked with one `--emit runtime` object (the engine systems' comparisons do this too). `OKAY_INTEROP_TARGET` picks the run:
`linux-x64` (default), `linux-x64-shared`, `windows-stand-ins`, `linux-arm64-okaycc` (our simulator), `linux-arm64`
(a real ARM64 machine). `NAME.only` limits a program to some runs. The same runner also runs the ports compared
with the engine's own C++ (`tests/okayscript_compare/interop/`, the `*_compare` programs): they include engine
headers, so they live outside `okayscript/`, which includes none. On 2026-12-05 the linux-x64 run passed 23 of 23
(12 in `interop/`, 11 in `tests/okayscript_compare/interop/`).

| Test | What it shows |
|---|---|
| `abi` | every System V class both ways: scalars of every width, struct pairs, structs in memory, many arguments |
| `c_self` | OkayScript calling its own `export "C"` functions through the C convention (AAPCS64 aggregates) |
| `cfunc` | C function pointers both ways, in locals, struct fields and module variables |
| `classes` | an export that builds, reads and drops a tree of class objects inside the object |
| `command_line_compare` | the port of the engine's command-line parser: a whole parser driven through one call (declarations and arguments in, a dump of every getter out), and its strtol/strtod readers alone; found a C++ bug (a NUL inside a number value) (design note 87) |
| `countdown_compare` | the port of the engine's Countdown and Cooldown timers: lists of operations run on both, every answer and the saved fields compared as bits after each (design note 88) |
| `css_color_compare` | the port of the engine's CSS colour reader: a 4-byte struct (`Rgba`) written through a `ref` parameter, left as it was on false; generated, damaged and random inputs and the declaration values and words of repository HTML (design note 86) |
| `component_lists_compare` | the port of the engine's object ids and component lists (`component_lists.okay`): the rules GameObject now takes from `ComponentListLogic.hpp` run on plain data against the port, an `int[]` from C (pointer and length), a `Map` inside a handle; 18,000 random steps, every list compared (design note 93) |
| `export_list` | an `export "C"` list (round E8): a method through a pointer and by value, slices read and written, `ref` parameters |
| `grid_path_compare` | the port of the engine's 2D grid pathfinding (A*, line test, smoothing): slices of structs (`GridCell`) both ways; the export list in its own file (`grid_path_c.okay`) so a windows-x64 program can import the port (design note 80) |
| `json_compare` | the port of the engine's JSON reader and writer: a recursive value (structs holding lists of themselves) dumped with every number's bits; the repository's JSON files as inputs; `to_chars`' shortest number text (design note 87) |
| `mixer_math_compare` | the port of the audio mixer's arithmetic (`Audio/MixerMath.hpp`): `ref` float and `double` parameters, float slices written in place, a `Vec3` returned by value; where glibc's `logf`/`expf` rounding decides, compared with the correctly rounded value (design note 83) |
| `navmesh_compare` | the port of the engine's navmesh queries: the C++ mesh's own arrays (structs holding a fixed array, `int[4]`) read as slices, a 132-byte struct by value, results written into two slices (design note 80); a kept mesh behind a `uint64_t` handle (an OkayScript struct of lists on the `okay.mem` heap, made by `create`, ended by `destroy`), its `Finalize`, paths, nearest polygons and raycasts (design note 81) |
| `data_asset_compare` | the port of the engine's data assets (`.okaydata`): an asset behind a `uint64_t` handle, values with 0 bytes, numbers read as C's strtod reads them (design note 90) |
| `import_settings_compare` | the port of the engine's asset kinds and import settings: lists of texts both ways as "<length>:<bytes>" items, a whole settings block compared as one report (every field, floats by their bits, the kept unknown keys, notes) (design note 90) |
| `noise_compare` | the port of the engine's noise functions, compared bit for bit with the C++ original (`tests/okayscript_compare/interop/`, like every `*_compare`) |
| `panic_in_host` | a panic inside an object: message, position, exit code 70 |
| `perception_compare` | the port of the engine's sight and hearing check: structs with `bool` fields passed and returned by value; where the C library's `acosf` rounding decides, compared with a correctly rounded acos (design note 80) |
| `save_text_compare` | the port of the engine's save-file text: a store of typed values behind a `uint64_t` handle, texts with any bytes (0 bytes included) both ways, the refusal message of a damaged file returned through a buffer (design note 90) |
| `spatial_fx_compare` | the port of the engine's distance, motion and room effects: a reverb (an OkayScript struct holding a `List<float>` and fixed arrays) behind a `uint64_t` handle, driven sample by sample and a block at a time; 16-byte structs by value both ways (design note 83) |
| `text_util_compare` | the port of the engine's text helpers, path checks and StringId hash: texts of any bytes in, texts and lists of texts out through a caller's buffer (each piece with a 4-byte length; asked again with more room when it is too small); the first compare that reads repository files (`ReadRepoFile`, `OKAY_INTEROP_ROOT`; design note 86) |
| `strtod_prefix` | okay.text's ReadF64Prefix against the C library's strtod: the value's bits, the bytes used and ERANGE on decimal, hexadecimal, inf and nan texts (design note 94) |
| `shared_runtime` | two systems built with `--shared-runtime` and one `--emit runtime` object: blocks freed by the other system both ways, one heap count, a direct call through `import` |
| `text_util_compare` | the port of the engine's text helpers, path checks and StringId hash: texts of any bytes in, texts and lists of texts out through a caller's buffer (each piece with a 4-byte length; asked again with more room when it is too small); the first compare that reads repository files (`ReadRepoFile`, `OKAY_INTEROP_ROOT`; design note 86) |
| `transform_tree_compare` | the port of the engine's transform hierarchy (`transform_tree.okay`): the engine's own `Transform.cpp` compiled into the test, a tree behind a handle, `Vec3` and `Quat` by value, `ref` struct results; 100,000 random steps and two fixed edge cases compared bit for bit, with the C++'s cache counters (design note 92) |
| `stream_compare` | the ports of the engine's streaming cell grid, LOD choice and mip budget: a grid behind a `uint64_t` handle whose hooks are one C function pointer kept in a struct field and called back with a `user` number; three C interfaces linked into one program; where the C library's `tanf` decides, the C++ is run again with a correctly rounded tangent (design note 84) |
| `throw_through` | a C++ exception through OkayScript frames |
| `tolerant_numbers_compare` | the port of the engine's tolerant float reader (nan and inf allowed), and okay.text's `ParseF32Status` against the C library's strtof on the halfway points between floats (design note 87) |
| `two_modules` | two OkayScript objects in one program, each with its own state |
| `typed_errors` | errors caught inside exports and returned as values |
| `varargs` | calls of a C function with `...` and the promotions |
| `vec3_compare` | the port of the engine's `Vec3`, 23 functions compared on 100,000 inputs |
| `wav_compare` | the port of the engine's WAV decoder: a byte slice in, a 32-byte `Limits` struct by value, samples and warning codes written into caller slices (a first call with no room asks for the sizes), error texts copied out (design note 83) |

`bash okayscript/native/tests/interop_windows.sh` links the Windows objects with MinGW and checks the resulting
programs' structure; running them on Windows is the `okaycodegen-run` workflow's job.

## Not done yet

- An OkayScript function that takes `...` itself (a `va_list` in the language).
- Structs through C function pointers; a null test for C function pointers.
- Exporting generic functions (write a non-generic wrapper) and `ref` or slice results; `string_view` parameters in an
  `export "C"` list (C text would have to be checked as UTF-8 first).
- Turning a panic into an error the host recovers from (the panic hook, `--panic-hook`, only reports it); a stack
  trace for a panic inside an object.
- Stopping okay.async's threads inside an object (they run until the process ends).
- Loading libraries in Linux programs OkayScript writes (they have no C library); other dlopen modes and
  LoadLibraryExW flags; a typed `Symbol<T>`.
- Static archives built by `okayscript` (link the `.o` files). (`@c_layout` came on 2026-12-10, design note 122; a
  struct crossing the boundary does not have to carry it yet.)
- MSVC's `link.exe` (only MinGW's linker was tried); `export "C"` in a windows-x64 executable.

## Sources

- Design: `docs/scripting/okayscript_systems_design.md` sections 6.7, 21 (C interop, linux-x64), 33 (Windows objects),
  37 (ARM64 objects, unwind tables), 40 (`...`), 41 (C function pointers), 42 (shared libraries), 35 (errors at the
  boundary).
- Design note section 72 (round E8: `export "C"` lists).
- Compiler: `okayscript/native/src/Check.cpp` (OS2040 to OS2042, what crosses; `ExportLists`, OS2180 and OS2181), `okayscript/native/src/Lower.cpp`
  (`PlanCCall`, `PlanMsCall`, `PlanA64Call`), `okayscript/native/src/Driver.cpp` (`--emit obj`).
- Tests: `okayscript/native/tests/interop/` and `run_interop.sh`, `interop_windows.sh`; refusals in
  `okayscript/native/tests/bad/` (`export_*`, `export_list_*`, `extern_*`, `cfunc_*`, `varargs_*`, `class_c_boundary`,
  `err_export_c`).
