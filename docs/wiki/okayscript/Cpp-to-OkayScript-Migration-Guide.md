# C++ to OkayScript Migration Guide

This page shows how common C++ code is written in OkayScript (compiled module files). Each section puts a C++
fragment next to an OkayScript program that was compiled and run with the real compiler; the output under each
program is the real output. The last sections list what C++ has that OkayScript does not have yet, and how to bring
C++ code over one function at a time through `export "C"` and `extern "C"`. Read [Getting Started](Getting-Started)
first if you have never built an OkayScript program.

**Contents**

- [The big differences in one table](#the-big-differences-in-one-table)
- [A file and main](#a-file-and-main)
- [Variables, numbers and casts](#variables-numbers-and-casts)
- [Structs and methods](#structs-and-methods)
- [Classes: shared objects (shared_ptr)](#classes-shared-objects-shared_ptr)
- [RAII and destructors](#raii-and-destructors)
- [unique_ptr and moves: Box and own](#unique_ptr-and-moves-box-and-own)
- [References and const references: ref and plain parameters](#references-and-const-references-ref-and-plain-parameters)
- [Templates: generics](#templates-generics)
- [Virtual functions: interfaces](#virtual-functions-interfaces)
- [std::vector, std::unordered_map, std::string](#stdvector-stdunordered_map-stdstring)
- [enum class, switch and std::variant: enum and match](#enum-class-switch-and-stdvariant-enum-and-match)
- [std::optional: T?](#stdoptional-t)
- [Exceptions: typed errors](#exceptions-typed-errors)
- [Lambdas and std::function](#lambdas-and-stdfunction)
- [Operator overloading](#operator-overloading)
- [std::thread, std::mutex, std::atomic](#stdthread-stdmutex-stdatomic)
- [Raw pointers: unsafe and ptr<T>](#raw-pointers-unsafe-and-ptrt)
- [Undefined behaviour that becomes a panic](#undefined-behaviour-that-becomes-a-panic)
- [What has no equivalent yet](#what-has-no-equivalent-yet)
- [Upgrading older OkayScript: okayscript migrate](#upgrading-older-okayscript-okayscript-migrate)
- [Moving a C++ project step by step](#moving-a-c-project-step-by-step)
- [Sources](#sources)

## The big differences in one table

| C++ | OkayScript | Note |
|---|---|---|
| `#include`, namespaces | `import a.b [as x]`; an imported file starts with `module name` | one module per file; names are used as `x.Name` |
| `int main() { ... }` | the statements at the top of the program file (or `function main()`) | no `main` needed; a top-level `return n` is the exit code |
| `int`, `long long`, `size_t` | `int`, `long`, `unsigned long` (also `signed char`, `short`, `unsigned char`, `unsigned short`, `unsigned int`, `float`, `double`, `bool`, `char`) | the C++ names, but the sizes are fixed on every target: `long` is 64-bit (also on Windows); [details below](#type-names-the-same-words-fixed-sizes) |
| `auto x = e;` | `var x = e` | semicolons are optional; a newline ends a statement |
| `const T&` parameter | a plain parameter `T x` | lent to read: no copy for big values, cannot be changed |
| `T&` parameter | `ref T x`, called as `F(ref y)` | the caller writes `ref` too |
| `T&&` / `std::move` | `own T x`, called as `F(own y)` | `y` cannot be used after the move (OS2059) |
| struct / class by value | `struct` | copied on assignment; methods inside |
| `std::shared_ptr<T>`, `weak_ptr` | `class`, `weak` field | counted references; no cycle collector |
| `std::unique_ptr<T>` | `Box<T>` | one owner, freed at its end |
| `R F(A a)` | `function F(A a) -> R` | the result type after `->`; nothing after the parameters for `void` (`R F(..)` in OkayScript is OS2101) |
| destructor `~T()` | `destructor() { .. }` | runs at scope end, newest first |
| constructor `T(..)` | `constructor(..) { .. }`, called as `T(args)` | or a literal `T { a = 1, b = 2 }`; one per type |
| templates | generics `function Max<T>(T a, T b) -> T`, constraints `<T: Shape>` | one compiled copy per type |
| virtual functions | `interface` + `struct S : I` | no inheritance of fields; an interface method may have a default body |
| `#ifdef _WIN32` | `when os == windows { .. }` | only the kept branch is checked; no text preprocessor |
| `do { } while (c);` | `do { } while (c)` | the same meaning |
| `std::vector`, `std::unordered_map`, `std::string` | `List<T>`, `Map<K, V>`, `string` (and `string_view` for borrowed text) | in the prelude, no import needed |
| exceptions | `function F() -> T throws E`, `try F()`, `F() catch v`, `try { } catch (E e) { }` | errors are enums (with data); no unwinding |
| `std::thread`, `std::mutex`, `std::atomic` | `spawn F(x)`, `Join()`, `sync.Mutex<T>`, `sync.Atomic<T>` | data races are compile errors |
| undefined behaviour (overflow, out of bounds) | a panic with a stack trace (exit code 70) | overflow wraps with `--release` |
| `std::cout << a << b` | `print(x)`: one value and a newline | build text with `string.Append...` |

## A file and main

```cpp
#include <cstdio>
int main() {
    std::printf("Hello, world!\n");
    return 0;
}
```

```okayscript run
print("Hello, world!")
```

```output
Hello, world!
```

There is no `main` to write: the program's top-level statements run in order, and `return n` there gives the exit
code (an explicit `function main()` returning nothing or `int` also works). `print` takes a value (an integer, float, `bool`,
`char` or `string_view`; several are written with a space between them) and adds a newline; it is always there, no import.

## Variables, numbers and casts

### Type names: the same words, fixed sizes

Since 2026-12-04 OkayScript's built-in types have the C++ names. The difference from C++ is that each size is fixed
and the same on every target (linux-x64, linux-arm64, windows-x64), where C++ leaves sizes to the platform:

| C++ (typical 64-bit Linux) | C++ (64-bit Windows) | OkayScript | Size in OkayScript |
|---|---|---|---|
| `signed char` / `int8_t` | the same | `signed char` | 1 byte |
| `unsigned char` / `uint8_t` | the same | `unsigned char` | 1 byte |
| `short` / `int16_t` | the same | `short` | 2 bytes |
| `unsigned short` / `uint16_t` | the same | `unsigned short` | 2 bytes |
| `int` / `int32_t` | the same | `int` | 4 bytes |
| `unsigned int` / `uint32_t` | the same | `unsigned int` | 4 bytes |
| `long` (8 bytes), `long long`, `int64_t` | `long` is **4 bytes**; `long long`, `int64_t` | `long` | 8 bytes everywhere |
| `unsigned long`, `size_t`, `uint64_t` | `unsigned long` is **4 bytes**; `size_t`, `uint64_t` | `unsigned long` | 8 bytes everywhere |
| `float` | the same | `float` | 4 bytes (IEEE 754 binary32) |
| `double` | the same | `double` | 8 bytes (IEEE 754 binary64) |
| `long double` | 8 bytes (MSVC), 16 (MinGW) | not available (OS2100: write `double`) | |
| `char` (1 byte, signed or unsigned) | the same | `char` is **one Unicode character** (4 bytes, unsigned); for a byte write `unsigned char` | 4 bytes |
| `std::string` | the same | `string` | 24 bytes (owns UTF-8 text) |
| `std::string_view` | the same | `string_view` | 16 bytes (UTF-8 bytes, pointer and length) |

Only these spellings are accepted. C++ spellings with other words (`long long`, `long int`, `short int`,
`signed int`, `unsigned long long`, `long double`) and `signed` or `unsigned` alone are refused with OS2100, which says
what to write ([Common Errors](Common-Errors-and-Solutions#os2100-not-a-type-name-in-okayscript)). Signed integers are
two's complement, as in C++20. When you call C through `extern "C"`, an OkayScript `long` matches C's `int64_t`
(`long long`), not Windows C's `long`: see [Native Library Interoperability](Native-Library-Interoperability).

### Numbers and casts

```cpp
int32_t a = 7;
int64_t b = a;               // widening is implicit
uint8_t c = (uint8_t)300;    // truncates to 44
double d = a / 2;            // 3.0: integer division first
```

```okayscript run
int a = 7
long b = a                // widening within one signedness is implicit
unsigned char c = (300 as unsigned int) as unsigned char
double d = (a / 2) as double
var e = 2.5              // var: the type comes from the value (double)
print(b)
print(c)
print(d)
print(e * 2.0)
```

```output
7
44
3.0
5.0
```

Rules that differ from C++:

- Mixing signed and unsigned needs `as` (no silent conversion). Integer to float needs `as` too.
- A number literal takes the type the place needs, and must fit: `unsigned char x = 300` is refused (OS2003).
- `print` of a float writes the shortest text that reads back as the same number, and always shows it is a float
  (`3.0`, `2.5`, not `3.000000`).
- `+ - *` overflow panics in a debug build and wraps with `--release`; see the last row of this page's first table.
- `~x` is C++'s `~x` without the promotion: on an `unsigned char` it stays an `unsigned char` (`~(uint8_t)15` is the
  `int` -16 in C++, 240 here).
- `std::min(a, b)` and `std::max(a, b)` are `math.MinOrFirst(a, b)` and `math.MaxOrFirst(a, b)` (the first argument
  when neither is smaller, so the same NaN and -0 answers); `math.Min`/`Max` are IEEE 754's minimumNumber/
  maximumNumber, which differ from them only on NaN and two zeros. `std::nearbyint(x)` and `std::rint(x)` (default
  rounding) are `math.RoundEven(x)`; `std::round(x)` is `math.Round(x)`.
- `static constexpr int kTable[] = {..};` is `const int[] kTable = [..]` at module level (read only; copy it to change
  it).

```okayscript run
import okay.math

const unsigned char[] kMasks = [1, 2, 4, 8]
unsigned char m = kMasks[3]
print(~m)
print(math.MinOrFirst(math.NAN, 2.0))
print(math.RoundEven(2.5))
```

```output
247
nan
2.0
```

## Structs and methods

```cpp
struct Vec2 {
    float x, y;
    float Length2() const { return x * x + y * y; }
    void Scale(float s) { x *= s; y *= s; }
};
Vec2 v{3, 4};
v.Scale(2);
```

```okayscript run
struct Vec2 {
    public float x
    public float y
    public function Length2(this) -> float {
        return x * x + y * y
    }
    public function Scale(ref this, float s) {
        x *= s
        y *= s
    }
}

Vec2 v = Vec2 { x = 3.0, y = 4.0 }
print(v.Length2())
v.Scale(2.0)
print(v.x)
Vec2 w = v               // a copy
w.x = 0.0
print(v.x)
```

```output
25.0
6.0
6.0
```

`this` reads (C++'s `const` method); `ref this` may change the struct. Fields are named directly inside methods.
A struct literal must set every field that has no starting value (`float x = 1.0` gives one). A constructor is written
`constructor(float x0, float y0) { x = x0; y = y0 }` in the struct (no `this`, no result); then `Vec2(1.0, 2.0)` runs
it. C++'s `float Length2() const` is `function Length2(this) -> float`: the result type comes after the parameters.

## Classes: shared objects (shared_ptr)

**Status: Implemented** (all three targets).

A `class` is an object on the heap with a reference count, like `std::shared_ptr<T>`: copying a reference adds one,
a reference that ends takes one, and at zero the destructor runs and the memory is freed. A `weak` field is a
`std::weak_ptr`: it reads as `T?`. There is no cycle collector: two objects that hold each other strongly stay alive
until a link is cut.

```cpp
auto a = std::make_shared<Counter>(1);
auto b = a;          // same object
b->Hit();
```

```okayscript run
import okay.mem

class Counter {
    long id
    public long hits = 10

    public constructor(long i) {
        id = i
    }
    public function Hit(ref this) {
        hits += 1
    }
    destructor() {
        print(id * 100 + hits)
    }
}

function Run() {
    Counter a = Counter(1)
    Counter b = a          // the same object: two references
    b.Hit()
    print(a.hits)
    print(a == b)          // the same object
    {
        Counter c = Counter(2)
    }                      // c ends: its destructor prints 210
    print(mem.LiveObjects())
}                          // a and b end: the destructor prints 111

Run()
print(mem.LiveObjects())
```

```output
11
true
210
1
111
0
```

A plain `class` cannot go to another thread (OS2082); write `shareable class` for atomic counts.

## RAII and destructors

**Status: Implemented.** A struct with a `destructor() { .. }` (C++'s `~T()`) is cleaned up when its owner ends: at the end of
the scope (newest first), when it is overwritten, at `break` and `return`. A value that was moved away is not cleaned
up twice (the compiler tracks moves that happen on some paths only).

```cpp
struct File {
    int id;
    ~File() { std::printf("close %d\n", id); }
};
```

```okayscript run
struct Res {
    public int id
    destructor() {
        print(-id)
    }
}

function Make(int id) -> Res {
    return Res { id = id }
}

Res a = Make(1)
Res b = Make(2)
a = Make(3)              // the old a (1) is cleaned up first
for (int i = 0; i < 2; i++) {
    Res t = Make(10 + i)
}                        // each t ends at the end of its turn
print(0)
```

```output
-1
-10
-11
0
-2
-3
```

`List`, `Map`, `string` and `Box` all have destructors, so a struct holding them needs nothing written: its fields end
with it. `okay.mem`'s `LiveBlocks()` counts the heap blocks still in use; tests end with it at 0.

## unique_ptr and moves: Box and own

```cpp
std::unique_ptr<Tree> left = std::make_unique<Tree>(...);
Consume(std::move(r));      // r is empty afterwards
```

`Box<T>` holds one T on the heap with one owner. A value that needs cleanup moves (never copies) when it is assigned
to a new variable, passed to an `own` parameter, stored in a field or returned; the old name cannot be used until it
is set again (OS2059).

```okayscript run
struct Res {
    public int id
    destructor() {
        print(-id)
    }
}

function Keep(own Res r) {
    print(r.id)
}                            // r ends here

enum Tree {
    Leaf,
    Node(long value, Box<Tree> left, Box<Tree> right),
}

function Sum(Tree t) -> long {
    match (t) {
        Leaf => return 0
        Node(v, l, r) => return v + Sum(l.Get()) + Sum(r.Get())
    }
}

Res a = Res { id = 5 }
Keep(own a)
Tree t = Tree.Node(1, Box<Tree>(Tree.Node(2, Box<Tree>(Tree.Leaf), Box<Tree>(Tree.Leaf))), Box<Tree>(Tree.Leaf))
print(Sum(t))
```

```output
5
-5
3
```

Using a moved value is refused:

```okayscript error=OS2059
module usemoved

struct Res {
    public int id
    destructor() {
    }
}

function Keep(own Res r) {
}

function main() {
    Res a = Res { id = 5 }
    Keep(own a)
    print(a.id)
}
```

```text
main.okay:15:11: error OS2059: `a` was moved on line 14: it cannot be used until it is set again
```

## References and const references: ref and plain parameters

| C++ | OkayScript |
|---|---|
| `function F(const Big& b)` | `function F(Big b)`: lent to read; a big struct is passed by address, not copied |
| `function F(Big& b)` | `function F(ref Big b)`, called `F(ref x)` |
| `int& At(size_t i)` | `function At(ref this, unsigned long i) -> ref int`: a `ref` result is a place (`h.At(2) = 30`) |
| `function F(Big b)` (a copy to change) | copy it into a local: `Big c = b` |

A plain parameter cannot be changed (OS2006); the caller must write `ref` at the call, so every change is visible
where it happens.

```cpp
void Swap(int& a, int& b) { int t = a; a = b; b = t; }
```

```okayscript run
function Swap(ref int a, ref int b) {
    int t = a
    a = b
    b = t
}

int x = 1
int y = 2
Swap(ref x, ref y)
print(x)
print(y)
```

```output
2
1
```

The compiler also refuses lending one thing to be changed twice in one call (`Swap(ref x, ref x)`, OS2049), which
C++ allows and which is a common aliasing bug.

## Templates: generics

**Status: Implemented.** Generic functions, structs and enums are compiled once per type used (as templates are).
A constraint `T: Shape` says which interface T must implement, and is checked once at the definition (unlike
templates, whose errors come at each use).

```cpp
template <class T> T Max(T a, T b) { return a > b ? a : b; }
template <class A, class B> struct Pair { A first; B second; };
```

```okayscript run
function Max<T>(T a, T b) -> T {
    if (a > b) return a
    return b
}

struct Pair<A, B> {
    public A first
    public B second
}

print(Max(3, 7))
print(Max(2.5, 1.5))
print(Max<long>(10, -2))
var p = Pair<int, string_view> { first = 1, second = "one" }
print(p.second)
print(int())             // T() is the zero value
```

```output
7
2.5
10
one
0
```

No template specialization, no variadic templates, no SFINAE. A non-type parameter (`template <std::size_t N>`) is a
`const` type parameter: `struct Fixed<T, const unsigned long N>` ([Functions and Control Flow](Functions-and-Control-Flow#const-type-parameters)).

## Virtual functions: interfaces

**Status: Implemented.** An `interface` lists methods; a struct or class says which interfaces it implements. A value
of interface type calls through a table (dynamic dispatch, like `virtual`). A generic `<T: Shape>` calls directly
(static dispatch). `x is S`, `if (x is S name)` and `x as S` look at which type an interface value holds (like
`dynamic_cast`). There is no inheritance of fields. What C++ does with a base class's non-pure virtual function is an
interface method with a **default body**; an interface may extend one other (`interface Solid : Shape`), and
`extend Type : I { .. }` adds an interface and methods to a type declared elsewhere. All three are explained on
[Structures and Objects](Structures-and-Objects#default-method-bodies).

```cpp
struct Shape { virtual double Area() const = 0; virtual ~Shape() = default; };
struct Circle : Shape { double r; double Area() const override { return 3 * r * r; } };
std::vector<std::unique_ptr<Shape>> shapes;
```

```okayscript run
interface Shape {
    function Area(this) -> double
}

struct Circle : Shape {
    public double r
    public function Area(this) -> double { return 3.0 * r * r }
}

struct Square : Shape {
    public double side
    public function Area(this) -> double { return side * side }
}

List<Shape> shapes = List<Shape>()
shapes.Push(Circle { r = 1.0 })
shapes.Push(Square { side = 2.0 })
double total = 0.0
for (unsigned long i = 0; i < shapes.Length(); i++) {
    total = total + shapes[i].Area()
}
print(total)
print(shapes[1] is Square)
```

```output
7.0
true
```

An interface value owns its struct (in a heap block of its own), like `unique_ptr<Shape>`.

## std::vector, std::unordered_map, std::string

**Status: Implemented.** `List<T>`, `Map<K, V>`, `string` and `Box<T>` are in the prelude. `string_view` is a borrowed piece of
text (a pointer and a length, like `std::string_view`); `string` owns its bytes (like `std::string`). Text is UTF-8.

| C++ | OkayScript |
|---|---|
| `v.push_back(x)`, `v.pop_back()`, `v.size()` | `l.Add(x)` (or `Push`), `l.RemoveLast()` (or `Pop`), `l.Count()` (or `Length()`) |
| `std::vector<int> v = {1, 2}`, `std::find(..) != end` | `List<int> l = [1, 2]`, `l.Contains(x)` (design note 126) |
| `v[i]` (read), `v[i] = x` | `l[i]` or `l.Get(i)`; `l.At(i) = x` or `l[i] = x` |
| `v.insert`, `v.erase(v.begin()+i)` | `l.Insert(i, x)`, `l.RemoveAt(i)` |
| `std::sort(v.begin(), v.end())`, with a comparator | `l.Sort()`, `l.SortBy((a, b) => a > b)` |
| `m[k] = v`, `m.count(k)`, `m.at(k)`, `m.erase(k)` | `m.Set(k, v)`, `m.Has(k)`, `m.Get(k)`, `m.Remove(k)` |
| `s += "x"`, `s += std::to_string(n)` | `s.Append("x")`, `s.AppendI64(n)` |
| `s.c_str()` / `std::string_view(s)` | `s.AsStr()` |
| `std::stoll(s)` | `ParseI64(text, ref n)` (returns bool) |

```okayscript run
List<long> l = List<long>()
for (long i = 0; i < 5; i++) {
    l.Push(i * i)
}
l.At(0) = 100
l.Sort()
print(l[0])
print(l.Length())

Map<string_view, int> words = Map<string_view, int>()
words.Set("cat", 1)
words.Set("dog", 2)
words.At("cat") += 10
print(words.Get("cat"))
print(words.Has("bird"))

string s = string("n=")
s.AppendI64(42)
s.Append(", pi=")
s.AppendF64(3.25)
print(s.AsStr())
print(s.Length())
```

```output
1
5
11
false
n=42, pi=3.25
13
```

Differences: no iterators and no `<algorithm>`; loop with an index or `foreach` (over arrays and slices). Reading a
missing index panics (no undefined behaviour). A `string_view` taken from a `string` must not be kept after the `string`
changes or ends; the compiler does not check this yet (see the last section).

## enum class, switch and std::variant: enum and match

**Status: Implemented.** A plain `enum` is `enum class`. An enum whose cases carry data is a tagged union, like
`std::variant`, and `match` takes it apart. `match` must cover every case (or have `_`), so adding a case finds every
place that must handle it.

```okayscript run
enum Shape {
    Circle(long r),
    Rect(long w, long h),
    Dot
}

function Area(Shape s) -> long {
    match (s) {
        Circle(r) => return 3 * r * r
        Rect(w, h) if w == h => return w * w
        Rect(w, h) => return w * h
        Dot => return 0
    }
}

print(Area(Shape.Circle(2)))
print(Area(Shape.Rect(2, 5)))
int day = 3
switch (day) {
    case 1: print("one")
    case 3: print("three")
    default: print("other")
}
```

```output
12
10
three
```

`switch` on integers, chars and enums exists too; it does not fall through (no `break` needed between cases).

## std::optional: T?

`T?` is an optional value: `Has(v)` or `None`, taken apart with `match`. Class references are never empty; a
reference that may be missing is written `Node?`.

```okayscript run
function Find(long[4] xs, long want) -> long? {
    for (unsigned long i = 0; i < 4; i++) {
        if (xs[i] == want) {
            return Optional<long>.Has(i as long)
        }
    }
    return Optional<long>.None
}

long[4] xs = [5, 7, 9, 11]
match (Find(xs, 9)) {
    Has(i) => print(i)
    None => print("missing")
}
match (Find(xs, 4)) {
    Has(i) => print(i)
    None => print("missing")
}
```

```output
2
missing
```

## Exceptions: typed errors

**Status: Implemented** (all three targets). A function that can fail says so: `function F(...) -> T throws E`, where E is an
enum (its cases may carry data, of any size, and may own a `string` or a `Box`). A small error comes back in a register
next to the result, a larger one in a slot the caller gives: there are no tables, no unwinding and no cost on the path
that works. Every call that can fail must be marked:

| C++ | OkayScript |
|---|---|
| `throw DivError::ByZero;` | `throw DivError.ByZero` |
| call and let it propagate | `try Div(a, b)` (the error goes on, unchanged) |
| `try { ... } catch (const DivError& e) { ... }` | `try { ... } catch (DivError e) { ... }` |
| catch and use a fallback | `Div(a, b) catch -1` |
| `catch (...)` | none: the error type is always known |

```okayscript run
enum DivError {
    ByZero,
    Negative,
}

function Div(long a, long b) -> long throws DivError {
    if (b == 0) {
        throw DivError.ByZero
    }
    if (a < 0 || b < 0) {
        throw DivError.Negative
    }
    return a / b
}

function Mean(long sum, long count) -> long throws DivError {
    return try Div(sum, count)
}

try {
    print(try Mean(10, 2))
    print(try Mean(10, 0))
    print(99)                // skipped: the line above failed
} catch (DivError e) {
    match (e) {
        ByZero => print("by zero")
        Negative => print("negative")
    }
}
print(Div(-1, 1) catch -1)
```

```output
5
by zero
-1
```

Forgetting `try` is a compile error, so an error can never be ignored by accident:

```okayscript error=OS2090
module forgot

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

What C++ exceptions do that typed errors do not: there is no `catch (...)` and no base class of errors (each function
names one error enum); constructors, destructors, `export "C"` and `extern "C"` functions and the function `spawn` starts
cannot throw (OS2095). `main`, interface methods, lambdas and function values may throw when they say `throws E`; full
rules: [Typed errors](Functions-and-Control-Flow#typed-errors-throws-try-catch). Bugs (out of bounds, overflow) are **panics**, not errors: they end the
program with a stack trace, and no `catch` sees them.

## Lambdas and std::function

A function type is written `(T, U) => R`. A lambda without `own` borrows the names it uses (it can change them) and
cannot outlive them, like a `[&]` lambda that the compiler checks; `own (..) => ..` keeps copies (like `[=]`, values
that need cleanup are moved in) and can be returned or stored.

```okayscript run
function Apply((int, int) => int f, int x, int y) -> int {
    return f(x, y)
}

function MakeAdder(int n) -> (int) => int {
    return own (int x) => x + n
}

print(Apply((a, b) => a * b, 4, 5))
int count = 0
(int) => void bump = (int k) => { count += k }
bump(3)
bump(4)
print(count)
(int) => int add5 = MakeAdder(5)
print(add5(10))
```

```output
20
7
15
```

A generic function cannot be used as a value (OS2011); wrap a call in a lambda.

## Operator overloading

Operators on your own structs and classes are methods with fixed names: `Plus` (+), `Minus` (-), `Times` (*),
`Divide` (/), `Remainder` (%), `Negate` (unary -), `Equals` (== and !=), `Compare` (< <= > >=, returns a signed
integer), `Get` and `At` (`x[i]` to read and to change). There is no `operator=`, `operator()`, `operator<<` or
conversion operator.

```okayscript run
struct V2 {
    public float x
    public float y
    public function Plus(this, V2 o) -> V2 { return V2 { x = x + o.x, y = y + o.y } }
    public function Times(this, float s) -> V2 { return V2 { x = x * s, y = y * s } }
    public function Equals(this, V2 o) -> bool { return x == o.x && y == o.y }
}

V2 a = V2 { x = 1.0, y = 2.0 }
V2 b = a + a * 2.0
print(b.x)
print(b.y)
print(b == V2 { x = 3.0, y = 6.0 })
```

```output
3.0
6.0
true
```

## std::thread, std::mutex, std::atomic

**Status: Implemented** on linux-x64; windows-x64 and linux-arm64 checked with stand-ins and the simulator, and the
thread programs run on real Windows and ARM64 machines in the `okaycodegen-run` workflow.

| C++ | OkayScript (`import okay.thread`, `import okay.sync`) |
|---|---|
| `std::thread t(F, x); t.join();` | `var t = spawn F(x)` then `t.Join()` (Join gives F's result) |
| `std::mutex` + the data it guards | `sync.Mutex<T>`: the lock owns its data; `var g = m.Lock()`, then `g.At()` / `g.Get()` |
| `std::atomic<int64_t>` | `sync.Atomic<long>` with `Add`, `Load`, `Store`... and a `sync.Order` |
| a bounded queue | `sync.Channel<T>(capacity)`: `Send`, `Receive(ref x)`, `Close` |
| `std::shared_ptr` across threads | `sync.Shared<T>` (`Clone()` per thread, `Get()` to read) |
| `thread_local` | `threadlocal` module variables |
| an OpenMP-style parallel loop | `thread.Each(count, parts, (first, end) => ..)` |

```okayscript run
module counter
import okay.thread
import okay.sync

sync.Mutex<long> total

function Add(long n, long step) {
    for (long i = 0; i < n; i++) {
        var g = total.Lock()
        g.At() += step
    }
}

function main() {
    var a = spawn Add(10000, 1)
    var b = spawn Add(10000, 2)
    Add(10000, 3)
    a.Join()
    b.Join()
    var g = total.Lock()
    print(g.Get())
}
```

```output
60000
```

The big difference: a data race is a compile error. A module variable used from a thread without a lock or an atomic
is refused:

```okayscript error=OS2084
module race
import okay.thread

long counter = 0

function Bump() {
    counter += 1
}

function main() {
    var t = spawn Bump()
    t.Join()
}
```

```text
main.okay:7:5: error OS2084: `counter` is a module variable that every thread shares, and `Bump` runs on the thread `spawn Bump` starts (main.okay:11) and uses it without synchronization (a data race): make it `threadlocal`, an Atomic or a Mutex, or give the thread its own value
```

Not there yet: spawning a method (write a function that takes the value with `own`). `std::condition_variable` is
`sync.Condition`, `std::shared_mutex` is `sync.RwLock`, `std::call_once` is `sync.Once`, `try_lock_for` is
`Mutex.LockFor`, and a thread pool is `thread.Pool`. See [Multithreading and Async](Multithreading-and-Async).

## Raw pointers: unsafe and ptr<T>

`ptr<T>` is a raw pointer. Holding one is safe; using it (`*p`, `p[i]`, `&x`, pointer arithmetic, casts between
pointers and integers) needs an `unsafe` block or `unsafe` function (OS2009). Arithmetic counts elements, as in C,
and so does `q - p`; C's `void*` is `ptr<void>` (cast to a `ptr<T>` before use).

```okayscript run
struct Four { public int a; public int b; public int c; public int d }

var f = Four { a = 0, b = 0, c = 0, d = 0 }
unsafe {
    ptr<int> p = &f as ptr<int>
    for (int i = 0; i < 4; i++) {
        p[i] = (i + 1) * 10
    }
    unsigned int v = 16909060
    ptr<unsigned char> bytes = &v as ptr<unsigned char>
    print(bytes[0])      // little-endian
}
print(f.c)
```

```output
4
30
```

There is no `new`/`delete`, `malloc`/`free` for normal code: use values, `Box`, `List` and `class`. `okay.mem` has
`Alloc`/`Free` (unsafe) for code that manages raw memory itself.

## Undefined behaviour that becomes a panic

These are undefined behaviour or unchecked in C++ and a **panic** in OkayScript (the program prints the message and a
stack trace and ends with exit code 70):

- an index outside an array, slice, `List` or `string_view`;
- integer overflow of `+ - *` and unary `-` (debug builds; wraps with `--release`);
- division or remainder by zero, the lowest value divided by -1, a shift by the width or more;
- `double as long` of NaN or a value out of range;
- `Get` of a missing key in a `Map`.

```okayscript panic
int[3] a = [1, 2, 3]
int i = 5
print(a[0])
print(a[i])
```

```output
1
```

```text
panic: index out of bounds (index 5, length 3)
  at main (main.okay:4:8)
```

## What has no equivalent yet

Use this list before porting. "Planned" items have a place in the design note
(`docs/scripting/okayscript_systems_design.md`); nothing here compiles today.

| C++ feature | State in OkayScript | What to do now |
|---|---|---|
| Inheritance of fields and method bodies | not in the language (by design) | interfaces + a field holding the shared part |
| Function overloading | not in the language (by design, design note 23.4) | different names, or default argument values |
| Multiple inheritance of interfaces (`interface C : A, B`), `extend` of a generic type (`extend List<T> { .. }`) | **Implemented** (round E6) | |
| `async`/`await`, coroutines (`co_await`) | **Implemented** (2026-12-05): `async function F() -> T` gives a task, `await t` inside an async function, `t.Wait()` elsewhere; no async methods, `await` only as a whole statement or value ([Multithreading and Async](Multithreading-and-Async#async-and-await)) | for an async method, an `async function` that takes the value with `own` |
| Signals and slots, observer lists, `std::function` callbacks lists | **Implemented**: `event Changed(int v)`, `emit`, `+=`, `-=` ([Structures and Objects](Structures-and-Objects)) | |
| RAII scope guards (`gsl::finally`, a lambda in a destructor) | **Implemented** (round E8): `defer stmt` ([Memory Management](Memory-Management)) | |
| Networking (`okay.net`) | **Done** (stage 14): TCP, UDP, addresses, name lookup, a poller; no TLS | |
| `constexpr` tables, compile-time evaluation beyond `const` | **Implemented** (design notes 57 and 67): a module variable or `const` from a call run while compiling (`const long K = F(5)`, `int[256] t = Table()`), with match, methods, List and string inside | |
| `bool operator==(const T&) const = default;`, `std::hash<T>`, `operator<=>` = default, a copy constructor, `operator<<` | **Implemented** (round E3): `struct T : Equality, Hashing, Ordered, Copying, Text`, each made field by field | |
| `#pragma pack(1)`, `alignas(16)` | **Implemented** (round E3): `@packed`, `@align(16)` before the struct | |
| an enum's name as text, its case count, a table indexed by an enum | **Implemented** (round E3): `e.Name()`, `E.Count`, `E.Cases()`, `E.FromValue(n)`, `float[E]` | |
| SIMD types and intrinsics | **Experimental**: `f32x4`, `i32x4` and eight more vector types with operators and methods, no intrinsic names ([Data Types and Variables](Data-Types-and-Variables#vectors-simd)) | scalar code where a conversion is missing |
| `printf`-style formatting, `$"..."` interpolation | not done | `string.Append`, `AppendI64`, `AppendF64` |
| `dynamic_cast` with inheritance chains | `is`/`as` on interface values only | |
| Variadic templates, template specialization | not done | (non-type template parameters are `const` type parameters, 2026-12-10) |
| Macros, the preprocessor | not in the language | functions and `const` |
| Borrow check of a `string_view` taken from a `string` | **Incomplete**: not checked (design note 22.6) | do not keep `s.AsStr()` after `s` changes or ends |
| Cycle collection for shared objects | not done | `weak` for back links |
| A file read part by part at an offset (seek), buffered `okay.io` | **Incomplete** (design note 28.5) | read whole files or use `File` writes/reads in order |
| Arrays over 1 MiB on the stack | **Planned** (23.2 row 23) | `List<T>` |
| Calling C++ classes or mangled names | not planned: C functions only | wrap C++ in `extern "C"` functions |
| macOS, Windows on ARM targets | parked (CLAUDE.md rule 14) | |
| WebAssembly (`--target wasm32`) | **Experimental**: no files or sockets in a page | the native targets for those |

## Upgrading older OkayScript: okayscript migrate

OkayScript written before December 2026 uses names that today's compiler refuses (OS2100, OS2101, OS2102, OS2109,
OS2120). One command upgrades a whole project, and the editor offers the same when such a project opens:

```text
okayscript migrate MyGame            a report: which files would change, and how (nothing is written)
okayscript migrate MyGame --diff     the same with each changed line
okayscript migrate MyGame --apply    a backup in MyGame/.okayscript-backup/<date-time>/, then the upgrade
```

What changes (old on the left):

```text
i32 count = 0                         int count = 0
str name                              string_view name
long Add(long a, long b) { }          function Add(long a, long b) -> long { }
void Init(ref this, long h) { }       constructor(long h) { }          (in a struct or a class)
update(dt) { }                        function update(dt) { }          (a script for the VM)
import std.math                       import okay.math
h = math.WrappingMul(h, k)            h *%= k
math.SinF32(x)                        math.Sin(x)
```

and, in module files, a run of `s.Append(..)`, `s.AppendU64(..)`, `s.PushByte(..)` lines on one string becomes one
`s.Append($"..")`, and an index loop over a List, array or slice that only reads its items becomes a `foreach`
(`for (int i = 0; i < 8; i++)` becomes `for i in 0..8`). A file the tool does not understand (an unclosed string or
bracket, not UTF-8, a result the parser or the compiler would refuse) is listed as refused and left as it is; while
one is refused `--apply` writes nothing unless `--skip-refused`. Running it again after `--apply` changes nothing.
In module files the `okayscript` built with the native compiler also writes `public` before each member that code
outside its type uses (members are private to their type by default since design note 75); the VM-only `okayscript`
says in its report that it could not. All options:
[Compiler Commands and Options](Compiler-Commands-and-Options#okayscript-migrate).

## Moving a C++ project step by step

The intended path (design note 23) is gradual, one function or class at a time, with both versions compared:

1. Pick code with a test. Write the OkayScript version as a module file with `export "C"` entry points.
2. Build it with `okayscript build --emit obj` and link the object into the C++ program; declare the functions in C++
   with `extern "C"`. Types that cross: integers, floats, `bool`, pointers, structs of those (laid out as C does),
   C function pointers. Not `string_view`, `string`, `List` or class references (OS2041).
3. Run both on the same inputs and compare results bit for bit. The engine's Noise was ported this way and gives
   bit-identical results on 100,000 inputs per function (`tests/okayscript_compare/interop/noise_compare.cpp`).
4. OkayScript can call the rest of the C++ code through `extern "C" { ... }` declarations (calls are `unsafe`).
5. Code that walks C++ objects (a scene, components, another library's classes) moves in two parts: the decisions
   move to OkayScript, and the C++ that reads the objects stays until those objects move. The C++ hands OkayScript
   plain structs of facts (written out with the same fields in the same order on both sides, flags as
   `unsigned char`), or a C callback with a context pointer when a fact must be read lazily, in order (a scene
   question, a device read). A C++ template that took a lambda becomes a small `extern "C"` thunk per lambda type
   that casts the context back. The engine's input glue was moved this way (`okayscript/engine/input/input.okay`,
   design note 59.11); its comparison test also records every callback's questions and checks both sides ask the
   same ones in the same order.
6. Call costs: a function the C++ inlined (a one-line check, a per-key test) is slower as a call into an object,
   and a callback that C++ inlined (a lambda) costs an indirect call each time. Measure both sides; a port that is
   slower does not run by default until it is not. The input glue, 1.6x to 3.2x slower per call, is in the engine
   with its C++ beside it and runs only when `OKAY_OKAYSCRIPT_INPUT=1` is set at start, so it can be tried in a release
   without making the release slower.

Details: [Native Library Interoperability](Native-Library-Interoperability).

## Sources

- Language behaviour: the test programs `okayscript/native/tests/run/*.okay` with their `.out` files (each example
  above is a shortened form of one: `class_basic`, `own_cleanup_order`, `own_moves`, `heap_box_tree`, `generics_basic`,
  `interfaces`, `list_basic`, `map_basic`, `string_basic`, `enum_match`, `err_basic`, `closures`, `operators`,
  `thread_mutex_counter`, `pointers`), refusals in `okayscript/native/tests/bad/`.
- Design and limits: `docs/scripting/okayscript_systems_design.md` sections 3 (memory), 22 (stages 4 and 5), 23.2 (what
  is missing), 29 (interfaces, closures, operators), 30 (threads), 35 (typed errors), 38 (classes), 47 (default bodies,
  `extend`, interface bases), 48 (`when`), 49 to 54 (the rest of typed errors).
- The standard library: `okayscript/okay/collections.okay`, `text.okay`, `mem.okay`, `sync.okay`, `thread.okay`.
