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
- [RAII and destructors: Cleanup](#raii-and-destructors-cleanup)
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
- [Moving a C++ project step by step](#moving-a-c-project-step-by-step)
- [Sources](#sources)

## The big differences in one table

| C++ | OkayScript | Note |
|---|---|---|
| `#include`, namespaces | `module name` first line, `import a.b [as x]` | one module per file; names are used as `x.Name` |
| `int`, `long long`, `size_t` | `i32`, `i64`, `u64` (also `i8 i16 u8 u16 u32 f32 f64 bool char`) | sizes are fixed on every target |
| `auto x = e;` | `var x = e` | semicolons are optional; a newline ends a statement |
| `const T&` parameter | a plain parameter `T x` | lent to read: no copy for big values, cannot be changed |
| `T&` parameter | `ref T x`, called as `F(ref y)` | the caller writes `ref` too |
| `T&&` / `std::move` | `own T x`, called as `F(own y)` | `y` cannot be used after the move (OS2059) |
| struct / class by value | `struct` | copied on assignment; methods inside |
| `std::shared_ptr<T>`, `weak_ptr` | `class`, `weak` field | counted references; no cycle collector |
| `std::unique_ptr<T>` | `Box<T>` | one owner, freed at its end |
| destructor | `void Cleanup(ref this)` | runs at scope end, newest first |
| constructor | `void Init(ref this, ...)`, called as `T(args)` | or a literal `T { a = 1, b = 2 }` |
| templates | generics `T Max<T>(T a, T b)`, constraints `<T: Shape>` | one compiled copy per type |
| virtual functions | `interface` + `struct S : I` | no inheritance of fields; an interface method may have a default body |
| `#ifdef _WIN32` | `when os == windows { .. }` | only the kept branch is checked; no text preprocessor |
| `do { } while (c);` | `do { } while (c)` | the same meaning |
| `std::vector`, `std::unordered_map`, `std::string` | `List<T>`, `Map<K, V>`, `String` (and `str` for borrowed text) | in the prelude, no import needed |
| exceptions | `T F() throws E`, `try F()`, `F() catch v`, `try { } catch (E e) { }` | errors are enums (with data); no unwinding |
| `std::thread`, `std::mutex`, `std::atomic` | `spawn F(x)`, `Join()`, `sync.Mutex<T>`, `sync.Atomic<T>` | data races are compile errors |
| undefined behaviour (overflow, out of bounds) | a panic with a stack trace (exit code 70) | overflow wraps with `--release` |
| `std::cout << a << b` | `print(x)`: one value and a newline | build text with `String.Append...` |

## A file and main

```cpp
#include <cstdio>
int main() {
    std::printf("Hello, world!\n");
    return 0;
}
```

```okayscript run
module hello

void main() {
    print("Hello, world!")
}
```

```output
Hello, world!
```

`main` returns nothing (exit code 0) or `i32` (the exit code). `print` takes one value (an integer, float, `bool`,
`char` or `str`) and adds a newline; it is always there, no import.

## Variables, numbers and casts

```cpp
int32_t a = 7;
int64_t b = a;               // widening is implicit
uint8_t c = (uint8_t)300;    // truncates to 44
double d = a / 2;            // 3.0: integer division first
```

```okayscript run
module numbers

void main() {
    i32 a = 7
    i64 b = a                // widening within one signedness is implicit
    u8 c = (300 as u32) as u8
    f64 d = (a / 2) as f64
    var e = 2.5              // var: the type comes from the value (f64)
    print(b)
    print(c)
    print(d)
    print(e * 2.0)
}
```

```output
7
44
3.0
5.0
```

Rules that differ from C++:

- Mixing signed and unsigned needs `as` (no silent conversion). Integer to float needs `as` too.
- A number literal takes the type the place needs, and must fit: `u8 x = 300` is refused (OS2003).
- `print` of a float writes the shortest text that reads back as the same number, and always shows it is a float
  (`3.0`, `2.5`, not `3.000000`).
- `+ - *` overflow panics in a debug build and wraps with `--release`; see the last row of this page's first table.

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
module vec

struct Vec2 {
    f32 x
    f32 y
    f32 Length2(this) {
        return x * x + y * y
    }
    void Scale(ref this, f32 s) {
        x *= s
        y *= s
    }
}

void main() {
    Vec2 v = Vec2 { x = 3.0, y = 4.0 }
    print(v.Length2())
    v.Scale(2.0)
    print(v.x)
    Vec2 w = v               // a copy
    w.x = 0.0
    print(v.x)
}
```

```output
25.0
6.0
6.0
```

`this` reads (C++'s `const` method); `ref this` may change the struct. Fields are named directly inside methods.
A struct literal must set every field that has no starting value (`f32 x = 1.0` gives one). A constructor is a method
named `Init`; then `Vec2(1.0, 2.0)` calls it.

## Classes: shared objects (shared_ptr)

**Status: Implemented** (all three targets).

A `class` is an object on the heap with a reference count, like `std::shared_ptr<T>`: copying a reference adds one,
a reference that ends takes one, and at zero `Cleanup` runs and the memory is freed. A `weak` field is a
`std::weak_ptr`: it reads as `T?`. There is no cycle collector: two objects that hold each other strongly stay alive
until a link is cut.

```cpp
auto a = std::make_shared<Counter>(1);
auto b = a;          // same object
b->Hit();
```

```okayscript run
module shared
import std.mem

class Counter {
    i64 id
    i64 hits = 10

    void Init(ref this, i64 i) {
        id = i
    }
    void Hit(ref this) {
        hits += 1
    }
    void Cleanup(ref this) {
        print(id * 100 + hits)
    }
}

void Run() {
    Counter a = Counter(1)
    Counter b = a          // the same object: two references
    b.Hit()
    print(a.hits)
    print(a == b)          // the same object
    {
        Counter c = Counter(2)
    }                      // c ends: Cleanup prints 210
    print(mem.LiveObjects())
}                          // a and b end: Cleanup prints 111

void main() {
    Run()
    print(mem.LiveObjects())
}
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

## RAII and destructors: Cleanup

**Status: Implemented.** A struct with a `Cleanup(ref this)` method is cleaned up when its owner ends: at the end of
the scope (newest first), when it is overwritten, at `break` and `return`. A value that was moved away is not cleaned
up twice (the compiler tracks moves that happen on some paths only).

```cpp
struct File {
    int id;
    ~File() { std::printf("close %d\n", id); }
};
```

```okayscript run
module raii

struct Res {
    i32 id
    void Cleanup(ref this) {
        print(-id)
    }
}

Res Make(i32 id) {
    return Res { id = id }
}

void main() {
    Res a = Make(1)
    Res b = Make(2)
    a = Make(3)              // the old a (1) is cleaned up first
    for (i32 i = 0; i < 2; i++) {
        Res t = Make(10 + i)
    }                        // each t ends at the end of its turn
    print(0)
}                            // b ends, then a (newest declared first)
```

```output
-1
-10
-11
0
-2
-3
```

`List`, `Map`, `String` and `Box` all have Cleanup, so a struct holding them needs nothing written: its fields end
with it. `std.mem`'s `LiveBlocks()` counts the heap blocks still in use; tests end with it at 0.

## unique_ptr and moves: Box and own

```cpp
std::unique_ptr<Tree> left = std::make_unique<Tree>(...);
Consume(std::move(r));      // r is empty afterwards
```

`Box<T>` holds one T on the heap with one owner. A value that needs cleanup moves (never copies) when it is assigned
to a new variable, passed to an `own` parameter, stored in a field or returned; the old name cannot be used until it
is set again (OS2059).

```okayscript run
module moves

struct Res {
    i32 id
    void Cleanup(ref this) {
        print(-id)
    }
}

void Keep(own Res r) {
    print(r.id)
}                            // r ends here

enum Tree {
    Leaf,
    Node(i64 value, Box<Tree> left, Box<Tree> right),
}

i64 Sum(Tree t) {
    match (t) {
        Leaf => return 0
        Node(v, l, r) => return v + Sum(l.Get()) + Sum(r.Get())
    }
}

void main() {
    Res a = Res { id = 5 }
    Keep(own a)
    Tree t = Tree.Node(1, Box<Tree>(Tree.Node(2, Box<Tree>(Tree.Leaf), Box<Tree>(Tree.Leaf))), Box<Tree>(Tree.Leaf))
    print(Sum(t))
}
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
    i32 id
    void Cleanup(ref this) {
    }
}

void Keep(own Res r) {
}

void main() {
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
| `void F(const Big& b)` | `void F(Big b)`: lent to read; a big struct is passed by address, not copied |
| `void F(Big& b)` | `void F(ref Big b)`, called `F(ref x)` |
| `int& At(size_t i)` | `ref i32 At(ref this, u64 i)`: a `ref` result is a place (`h.At(2) = 30`) |
| `void F(Big b)` (a copy to change) | copy it into a local: `Big c = b` |

A plain parameter cannot be changed (OS2006); the caller must write `ref` at the call, so every change is visible
where it happens.

```cpp
void Swap(int& a, int& b) { int t = a; a = b; b = t; }
```

```okayscript run
module refs

void Swap(ref i32 a, ref i32 b) {
    i32 t = a
    a = b
    b = t
}

void main() {
    i32 x = 1
    i32 y = 2
    Swap(ref x, ref y)
    print(x)
    print(y)
}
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
module gen

T Max<T>(T a, T b) {
    if (a > b) return a
    return b
}

struct Pair<A, B> {
    A first
    B second
}

void main() {
    print(Max(3, 7))
    print(Max(2.5, 1.5))
    print(Max<i64>(10, -2))
    var p = Pair<i32, str> { first = 1, second = "one" }
    print(p.second)
    print(i32())             // T() is the zero value
}
```

```output
7
2.5
10
one
0
```

No template specialization, no non-type parameters (`template <int N>`), no variadic templates, no SFINAE.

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
module shapes

interface Shape {
    f64 Area(this)
}

struct Circle : Shape {
    f64 r
    f64 Area(this) { return 3.0 * r * r }
}

struct Square : Shape {
    f64 side
    f64 Area(this) { return side * side }
}

void main() {
    List<Shape> shapes = List<Shape>()
    shapes.Push(Circle { r = 1.0 })
    shapes.Push(Square { side = 2.0 })
    f64 total = 0.0
    for (u64 i = 0; i < shapes.Length(); i++) {
        total = total + shapes[i].Area()
    }
    print(total)
    print(shapes[1] is Square)
}
```

```output
7.0
true
```

An interface value owns its struct (in a heap block of its own), like `unique_ptr<Shape>`.

## std::vector, std::unordered_map, std::string

**Status: Implemented.** `List<T>`, `Map<K, V>`, `String` and `Box<T>` are in the prelude. `str` is a borrowed piece of
text (a pointer and a length, like `std::string_view`); `String` owns its bytes (like `std::string`). Text is UTF-8.

| C++ | OkayScript |
|---|---|
| `v.push_back(x)`, `v.pop_back()`, `v.size()` | `l.Push(x)`, `l.Pop()`, `l.Length()` |
| `v[i]` (read), `v[i] = x` | `l[i]` or `l.Get(i)`; `l.At(i) = x` or `l[i] = x` |
| `v.insert`, `v.erase(v.begin()+i)` | `l.Insert(i, x)`, `l.RemoveAt(i)` |
| `std::sort(v.begin(), v.end())`, with a comparator | `l.Sort()`, `l.SortBy((a, b) => a > b)` |
| `m[k] = v`, `m.count(k)`, `m.at(k)`, `m.erase(k)` | `m.Set(k, v)`, `m.Has(k)`, `m.Get(k)`, `m.Remove(k)` |
| `s += "x"`, `s += std::to_string(n)` | `s.Append("x")`, `s.AppendI64(n)` |
| `s.c_str()` / `std::string_view(s)` | `s.AsStr()` |
| `std::stoll(s)` | `ParseI64(text, ref n)` (returns bool) |

```okayscript run
module coll

void main() {
    List<i64> l = List<i64>()
    for (i64 i = 0; i < 5; i++) {
        l.Push(i * i)
    }
    l.At(0) = 100
    l.Sort()
    print(l[0])
    print(l.Length())

    Map<str, i32> words = Map<str, i32>()
    words.Set("cat", 1)
    words.Set("dog", 2)
    words.At("cat") += 10
    print(words.Get("cat"))
    print(words.Has("bird"))

    String s = String("n=")
    s.AppendI64(42)
    s.Append(", pi=")
    s.AppendF64(3.25)
    print(s.AsStr())
    print(s.Length())
}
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
missing index panics (no undefined behaviour). A `str` taken from a `String` must not be kept after the String
changes or ends; the compiler does not check this yet (see the last section).

## enum class, switch and std::variant: enum and match

**Status: Implemented.** A plain `enum` is `enum class`. An enum whose cases carry data is a tagged union, like
`std::variant`, and `match` takes it apart. `match` must cover every case (or have `_`), so adding a case finds every
place that must handle it.

```okayscript run
module shapes2

enum Shape {
    Circle(i64 r),
    Rect(i64 w, i64 h),
    Dot
}

i64 Area(Shape s) {
    match (s) {
        Circle(r) => return 3 * r * r
        Rect(w, h) if w == h => return w * w
        Rect(w, h) => return w * h
        Dot => return 0
    }
}

void main() {
    print(Area(Shape.Circle(2)))
    print(Area(Shape.Rect(2, 5)))
    i32 day = 3
    switch (day) {
        case 1: print("one")
        case 3: print("three")
        default: print("other")
    }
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
module opt

i64? Find(i64[4] xs, i64 want) {
    for (u64 i = 0; i < 4; i++) {
        if (xs[i] == want) {
            return Optional<i64>.Has(i as i64)
        }
    }
    return Optional<i64>.None
}

void main() {
    i64[4] xs = [5, 7, 9, 11]
    match (Find(xs, 9)) {
        Has(i) => print(i)
        None => print("missing")
    }
    match (Find(xs, 4)) {
        Has(i) => print(i)
        None => print("missing")
    }
}
```

```output
2
missing
```

## Exceptions: typed errors

**Status: Implemented** (all three targets). A function that can fail says so: `T F(...) throws E`, where E is an
enum (its cases may carry data, of any size, and may own a `String` or a `Box`). A small error comes back in a register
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
module errors

enum DivError {
    ByZero,
    Negative,
}

i64 Div(i64 a, i64 b) throws DivError {
    if (b == 0) {
        throw DivError.ByZero
    }
    if (a < 0 || b < 0) {
        throw DivError.Negative
    }
    return a / b
}

i64 Mean(i64 sum, i64 count) throws DivError {
    return try Div(sum, count)
}

void main() {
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
}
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

i64 F() throws E {
    throw E.Bad
}

void main() {
    print(F())
}
```

```text
main.okay:10:11: error OS2090: `F` can fail with E, and the error cannot be ignored: write `try F(..)` to pass it on, or `F(..) catch value` to use a value instead
```

What C++ exceptions do that typed errors do not: there is no `catch (...)` and no base class of errors (each function
names one error enum); `Init`, `Cleanup`, `export "C"` and `extern "C"` functions and the function `spawn` starts
cannot throw (OS2095). `main`, interface methods, lambdas and function values may throw when they say `throws E`; full
rules: [Typed errors](Functions-and-Control-Flow#typed-errors-throws-try-catch). Bugs (out of bounds, overflow) are **panics**, not errors: they end the
program with a stack trace, and no `catch` sees them.

## Lambdas and std::function

A function type is written `(T, U) => R`. A lambda without `own` borrows the names it uses (it can change them) and
cannot outlive them, like a `[&]` lambda that the compiler checks; `own (..) => ..` keeps copies (like `[=]`, values
that need cleanup are moved in) and can be returned or stored.

```okayscript run
module lambdas

i32 Apply((i32, i32) => i32 f, i32 x, i32 y) {
    return f(x, y)
}

(i32) => i32 MakeAdder(i32 n) {
    return own (i32 x) => x + n
}

void main() {
    print(Apply((a, b) => a * b, 4, 5))
    i32 count = 0
    (i32) => void bump = (i32 k) => { count += k }
    bump(3)
    bump(4)
    print(count)
    (i32) => i32 add5 = MakeAdder(5)
    print(add5(10))
}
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
module ops

struct V2 {
    f32 x
    f32 y
    V2 Plus(this, V2 o) { return V2 { x = x + o.x, y = y + o.y } }
    V2 Times(this, f32 s) { return V2 { x = x * s, y = y * s } }
    bool Equals(this, V2 o) { return x == o.x && y == o.y }
}

void main() {
    V2 a = V2 { x = 1.0, y = 2.0 }
    V2 b = a + a * 2.0
    print(b.x)
    print(b.y)
    print(b == V2 { x = 3.0, y = 6.0 })
}
```

```output
3.0
6.0
true
```

## std::thread, std::mutex, std::atomic

**Status: Implemented** on linux-x64; windows-x64 and linux-arm64 checked with stand-ins and the simulator, and the
thread programs run on real Windows and ARM64 machines in the `okaycodegen-run` workflow.

| C++ | OkayScript (`import std.thread`, `import std.sync`) |
|---|---|
| `std::thread t(F, x); t.join();` | `var t = spawn F(x)` then `t.Join()` (Join gives F's result) |
| `std::mutex` + the data it guards | `sync.Mutex<T>`: the lock owns its data; `var g = m.Lock()`, then `g.At()` / `g.Get()` |
| `std::atomic<int64_t>` | `sync.Atomic<i64>` with `Add`, `Load`, `Store`... and a `sync.Order` |
| a bounded queue | `sync.Channel<T>(capacity)`: `Send`, `Receive(ref x)`, `Close` |
| `std::shared_ptr` across threads | `sync.Shared<T>` (`Clone()` per thread, `Get()` to read) |
| `thread_local` | `threadlocal` module variables |
| an OpenMP-style parallel loop | `thread.ParallelFor(job, count, parts)` |

```okayscript run
module counter
import std.thread
import std.sync

sync.Mutex<i64> total

void Add(i64 n, i64 step) {
    for (i64 i = 0; i < n; i++) {
        var g = total.Lock()
        g.At() += step
    }
}

void main() {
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
import std.thread

i64 counter = 0

void Bump() {
    counter += 1
}

void main() {
    var t = spawn Bump()
    t.Join()
}
```

```text
main.okay:7:5: error OS2084: `counter` is a module variable that every thread shares, and `Bump` runs on the thread `spawn Bump` starts (main.okay:11) and uses it without synchronization (a data race): make it `threadlocal`, an Atomic or a Mutex, or give the thread its own value
```

Not there yet: spawning a lambda or a method (write a function that takes the value with `own`), `std::condition_variable`
style waits other than Channel, read-write locks, thread pools, timed waits. See [Multithreading and
Async](Multithreading-and-Async).

## Raw pointers: unsafe and ptr<T>

`ptr<T>` is a raw pointer. Holding one is safe; using it (`*p`, `p[i]`, `&x`, pointer arithmetic, casts between
pointers and integers) needs an `unsafe` block or `unsafe` function (OS2009). Arithmetic counts elements, as in C.

```okayscript run
module ptrs

struct Four { i32 a; i32 b; i32 c; i32 d }

void main() {
    var f = Four { a = 0, b = 0, c = 0, d = 0 }
    unsafe {
        ptr<i32> p = &f as ptr<i32>
        for (i32 i = 0; i < 4; i++) {
            p[i] = (i + 1) * 10
        }
        u32 v = 16909060
        ptr<u8> bytes = &v as ptr<u8>
        print(bytes[0])      // little-endian
    }
    print(f.c)
}
```

```output
4
30
```

There is no `new`/`delete`, `malloc`/`free` for normal code: use values, `Box`, `List` and `class`. `std.mem` has
`Alloc`/`Free` (unsafe) for code that manages raw memory itself.

## Undefined behaviour that becomes a panic

These are undefined behaviour or unchecked in C++ and a **panic** in OkayScript (the program prints the message and a
stack trace and ends with exit code 70):

- an index outside an array, slice, `List` or `str`;
- integer overflow of `+ - *` and unary `-` (debug builds; wraps with `--release`);
- division or remainder by zero, the lowest value divided by -1, a shift by the width or more;
- `f64 as i64` of NaN or a value out of range;
- `Get` of a missing key in a `Map`.

```okayscript panic
module oob

void main() {
    i32[3] a = [1, 2, 3]
    i32 i = 5
    print(a[0])
    print(a[i])
}
```

```output
1
```

```text
panic: index out of bounds (index 5, length 3)
  at main (main.okay:7:12)
```

## What has no equivalent yet

Use this list before porting. "Planned" items have a place in the design note
(`docs/scripting/okayscript_systems_design.md`); nothing here compiles today.

| C++ feature | State in OkayScript | What to do now |
|---|---|---|
| Inheritance of fields and method bodies | not in the language (by design) | interfaces + a field holding the shared part |
| Function overloading | not in the language (by design, design note 23.4) | different names, or default argument values |
| Multiple inheritance of interfaces (`interface C : A, B`), `extend` of a generic type | not done (OS2011) | one base per interface (a chain is fine); for a generic type, list the interface in its declaration |
| `async`/`await`, coroutines | **Planned** (stage 14) | threads and channels |
| Networking (`std.net`) | **Planned** (stage 14) | C functions through `extern "C"` |
| `constexpr` tables, compile-time evaluation beyond `const` | **Planned** (23.2 row 21) | fill a table at start-up |
| SIMD types and intrinsics | **Planned** (23.2 row 22) | scalar code |
| `printf`-style formatting, `$"..."` interpolation | not done | `String.Append`, `AppendI64`, `AppendF64` |
| `dynamic_cast` with inheritance chains | `is`/`as` on interface values only | |
| Variadic templates, template specialization, non-type template parameters | not done | |
| Macros, the preprocessor | not in the language | functions and `const` |
| Borrow check of a `str` taken from a `String` | **Incomplete**: not checked (design note 22.6) | do not keep `s.AsStr()` after `s` changes or ends |
| Cycle collection for shared objects | not done | `weak` for back links |
| A file read part by part at an offset (seek), buffered `std.io` | **Incomplete** (design note 28.5) | read whole files or use `File` writes/reads in order |
| Arrays over 1 MiB on the stack | **Planned** (23.2 row 23) | `List<T>` |
| Calling C++ classes or mangled names | not planned: C functions only | wrap C++ in `extern "C"` functions |
| macOS, Windows on ARM, WebAssembly targets | parked (CLAUDE.md rule 14) | |

## Moving a C++ project step by step

The intended path (design note 23) is gradual, one function or class at a time, with both versions compared:

1. Pick code with a test. Write the OkayScript version as a module file with `export "C"` entry points.
2. Build it with `okayscript build --emit obj` and link the object into the C++ program; declare the functions in C++
   with `extern "C"`. Types that cross: integers, floats, `bool`, pointers, structs of those (laid out as C does),
   C function pointers. Not `str`, `String`, `List` or class references (OS2041).
3. Run both on the same inputs and compare results bit for bit. The engine's Noise was ported this way and gives
   bit-identical results on 100,000 inputs per function (`okayscript/native/tests/interop/noise_compare.cpp`).
4. OkayScript can call the rest of the C++ code through `extern "C" { ... }` declarations (calls are `unsafe`).

Details: [Native Library Interoperability](Native-Library-Interoperability).

## Sources

- Language behaviour: the test programs `okayscript/native/tests/run/*.okay` with their `.out` files (each example
  above is a shortened form of one: `class_basic`, `own_cleanup_order`, `own_moves`, `heap_box_tree`, `generics_basic`,
  `interfaces`, `list_basic`, `map_basic`, `string_basic`, `enum_match`, `err_basic`, `closures`, `operators`,
  `thread_mutex_counter`, `pointers`), refusals in `okayscript/native/tests/bad/`.
- Design and limits: `docs/scripting/okayscript_systems_design.md` sections 3 (memory), 22 (stages 4 and 5), 23.2 (what
  is missing), 29 (interfaces, closures, operators), 30 (threads), 35 (typed errors), 38 (classes), 47 (default bodies,
  `extend`, interface bases), 48 (`when`), 49 to 54 (the rest of typed errors).
- The standard library: `okayscript/std/collections.okay`, `text.okay`, `mem.okay`, `sync.okay`, `thread.okay`.
