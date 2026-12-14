# Memory Management

Compiled OkayScript has no garbage collector. Every value has exactly one **owner** (a variable, a field, a list item),
and the value is cleaned up when its owner ends. Functions **borrow** values for the length of one call; a borrow can
never be stored, so it can never point at something that is gone. Sharing on the heap is explicit: a `class` object is
counted (reference counting), and a `weak` field does not count. Raw pointers exist only inside `unsafe`. This page
explains each rule, what the compiler refuses (with the error code), what is checked while the program runs (panics),
and what is not checked yet.

This page is about **module files** (files that start with `module name`, compiled by `okayscript build`). Scripts run
by the script VM (`okayscript file.okay`) manage memory for you and are described in [Getting Started](Getting-Started).

## Contents

- [The model in one table](#the-model-in-one-table)
- [Values that need cleanup](#values-that-need-cleanup)
- [Cleanup: when a value ends](#cleanup-when-a-value-ends)
- [Moves](#moves)
- [Parameter modes: read, ref and own](#parameter-modes-read-ref-and-own)
- [Exclusive change](#exclusive-change)
- [ref results](#ref-results)
- [Views of strings](#views-of-strings)
- [Module variables](#module-variables)
- [The heap: okay.mem](#the-heap-okaymem)
- [Box](#box)
- [unsafe and raw pointers](#unsafe-and-raw-pointers)
- [Safe forms instead of pointers](#safe-forms-instead-of-pointers)
- [defer: code that runs when a block is left](#defer-code-that-runs-when-a-block-is-left)
- [Classes: shared objects with reference counts](#classes-shared-objects-with-reference-counts)
- [Weak fields](#weak-fields)
- [The leak report](#the-leak-report)
- [What panics](#what-panics)
- [What is not checked yet](#what-is-not-checked-yet)
- [Planned](#planned)
- [Sources](#sources)

## The model in one table

| Check | When | Status |
|---|---|---|
| Use before set, use after move | compile time (OS2007, OS2059) | **Implemented** (linux-x64, linux-arm64, windows-x64) |
| A borrow kept too long (`ref` result into a local) | compile time (OS2061) | **Implemented** |
| Two changes of one value in one call | compile time (OS2049) | **Implemented** |
| Array, slice, `string_view` and List index out of range | run time: a panic | **Implemented** |
| Integer overflow | debug builds: a panic; `--release`: wraps | **Implemented** |
| Use after free of a class object | prevented by counts, pins and a run-time "busy" check | **Implemented** |
| Data races between threads | compile time (see [Multithreading and Async](Multithreading-and-Async)) | **Implemented** |
| A `string_view` taken from a `string` used after the `string` changed, or kept longer than it | compile time: OS2155 to OS2158 (the view rule, round E5) | **Implemented** |
| Anything done through raw pointers in `unsafe` | not checked | by design |
| A `defer` that would read a variable moved or a view changed before it runs, or leave its block itself | compile time: OS2183 to OS2186 (round E8) | **Implemented** |
| A null pointer given by C to an `export "C"` list's function | run time: a panic that names the function and the parameter (round E8) | **Implemented** |
| Stack overflow | linux-x64: a panic with a message (exit code 70), on `main` and on spawned threads; linux-arm64 and windows-x64: the process is killed by the system, no message | **Incomplete** (linux-x64 done) |

"Debug build" means `okayscript build file.okay` with no option; "release build" means `okayscript build file.okay
--release`. The three targets are `linux-x64` (the default on Linux), `linux-arm64` and `windows-x64`. Everything on
this page works on all three; linux-arm64 is run in the project's own ARM64 simulator and windows-x64 through Linux
stand-ins of the Windows functions in the tests here, and on real machines in a separate GitHub workflow.

## Values that need cleanup

A type **needs cleanup** when it has a destructor or holds a value that needs cleanup. The standard library's
`string`, `List<T>`, `Map<K, V>`, `Box<T>`, `fs.File`, `sync.Mutex<T>`, `sync.Channel<T>`, `dynamic` and every class
reference need cleanup. Numbers, `bool`, `char`, `string_view`, raw pointers, plain enums, and structs and arrays made only of those do
not.

The difference matters for one thing: **a value that needs cleanup moves; every other value is copied.**

## Cleanup: when a value ends

**Status: Implemented** on all three targets.

A struct or class can have one destructor, written `destructor() { ... }` in its declaration (no `function`, no
`this`, no parameters; before 2026-12-05 it was a method `void Cleanup(ref this)`, now OS2101). The compiler calls it;
calling it by hand is refused (OS2045). A value is cleaned up:

- when the block that declared its variable ends (the newest variable first);
- when its variable is given a new value (the old value is cleaned up first);
- after its statement, when it is a new value that was only lent (`Print(MakeString().AsStr())`);
- on `return`, `break` and `continue`, for the variables they leave;
- on the error path of a [typed error](Functions-and-Control-Flow), exactly as on `return`.

The variables of a program file's top-level code (design note 65) are locals of the program's `main`: they end in
the reverse order of their declarations after the last statement, at a top-level `return`, or when an error leaves the
top-level code; then the module variables of the imported modules that hold a class reference, then (in a debug
build) the leak report. A panic ends the program without cleanup, as anywhere.

A struct's own destructor runs first, then its fields are cleaned up in the order they are declared.

```okayscript run
struct Noisy {
    public string_view name
    destructor() {
        print(name)
    }
}

struct Pair {
    public Noisy first
    public Noisy second
    destructor() {
        print("pair")
    }
}

Pair p = Pair { first = Noisy { name = "first" }, second = Noisy { name = "second" } }
Noisy a = Noisy { name = "a" }
Noisy b = Noisy { name = "b" }
b = Noisy { name = "new b" }
print("end of main")
```

```output
b
end of main
new b
a
pair
first
second
```

A destructor cannot be called by hand:

```okayscript error=OS2045
module main

struct Temp {
    public long id
    destructor() { print(id) }
}

function main() {
    Temp t = Temp { id = 1 }
    t.destructor()
}
```

```text
main.okay:10:7: error OS2045: the destructor runs by itself when the owner of the value ends; it is not called by hand
        t.destructor()
          ^
```

A value that needs cleanup must be valid as all zero bytes, and the destructor of an all-zero value must do nothing:
arrays, fields and `T()` start as zeros, and such a value may be cleaned up without ever being set to anything else.
The standard library's types follow this rule; your own destructors must too (for example, test a pointer field
for 0 before freeing it).

## Moves

**Status: Implemented** on all three targets.

Assigning a value that needs cleanup to another variable, passing it to an `own` parameter, putting it in a struct
literal, an enum case or a list, or returning it **moves** it. The old variable is not cleaned up, and reading it is
refused until it is given a value again:

```okayscript error=OS2059
module main

function main() {
    string a = string("hello")
    string b = a
    print(a.AsStr())
}
```

```text
main.okay:6:11: error OS2059: `a` was moved on line 5: it cannot be used until it is set again
        print(a.AsStr())
              ^
```

The rules the checker applies:

- A move on only one path of an `if` counts: after the `if` the variable may be moved, so it cannot be read (OS2059).
  At run time a hidden "drop flag" (one stack word) remembers whether it still owns its value, so it is cleaned up only
  when it does.
- A variable declared before a loop cannot move inside the loop unless it is given a new value before the round ends
  (or the loop `break`s right after the move) (OS2059).
- A value cannot move out of something that is only lent: a parameter without `own`, a `foreach` name or a `match`
  name (OS2057).
- A value cannot move out of a field, an array or list element, or a `ref` result (OS2058). Use a method that takes it
  out (`List.Pop`, `List.RemoveAt`, `Box.Take`) or put another value in its place.
- Moving one field out of a struct ("partial move") is refused, not tracked.

```okayscript error=OS2058
module main

function main() {
    List<string> names = List<string>()
    names.Push(string("ann"))
    string first = names[0]
}
```

```text
main.okay:6:20: error OS2058: a string cannot move out of a field, an element or a place a call lends: it stays with its owner (put another value in its place, or call a method that takes it out)
        string first = names[0]
                       ^
```

This program shows moves into a function, out of a function, on one path of an `if`, and in a loop. `LiveBlocks()`
(from `okay.mem`, always available) counts the heap blocks still in use; 0 at the end means nothing leaked.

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

function Keep(own Res r) {
    print(r.id)
}

function Maybe(bool give) {
    Res a = Make(30)
    if (give) {
        Keep(own a)
    }
    print(0)
}

Res a = Make(1)
Res b = a              // moves: only b is cleaned up
Maybe(true)            // a moves into Keep, which cleans it up
Maybe(false)           // a stays, and is cleaned up at the end of Maybe
for (int i = 0; i < 2; i++) {
    Res r = Make(100 + i)
    Keep(own r)        // moved out every round
}
List<string> words = List<string>()
words.Push(string("kept"))
string last = words.Pop()
print(last.AsStr())
print(words.Length())
```

```output
30
-30
0
0
-30
100
-100
101
-101
kept
0
-1
```

Values that do not need cleanup are copied. A struct of numbers can be used after it was assigned, and changing the
copy does not change the original:

```okayscript run
struct Point {
    public int x
    public int y
}

Point a = Point { x = 1, y = 2 }
Point b = a
b.x = 10
print(a.x)
print(b.x)
```

```output
1
10
```

There is no general "copy this value" operation for types that need cleanup. Make a new value from the old one:
`string copy = string(original.AsStr())`.

## Parameter modes: read, ref and own

**Status: Implemented** on all three targets.

Every parameter has one of three modes. The mode is written before the parameter's type, and again at the call:

| Parameter | At the call | What the function may do | Cost |
|---|---|---|---|
| `T x` (no word) | `F(a)` | read `a`, not change it, not keep it | a value that needs cleanup is passed by address; small values in registers |
| `ref T x` | `F(ref a)` | read and change `a` in place | an address |
| `own T x` | `F(own a)` or `F(a)` | take `a`: the function owns it and cleans it up | a copy of the bytes; `a` is then moved |

- Writing to a read parameter is refused (OS2006).
- A `ref` parameter must get `ref` at the call, and a parameter that is not `ref` must not (OS2048). The argument of a
  `ref` parameter must have exactly the parameter's type (OS2002), and must be a place (a variable, a field, an array
  element, a `ref` result), not a constant (OS2022).
- `own` at the call is optional; it documents the move.
- A `ref` parameter cannot have a default value (OS2066).
- Methods use the same words for `this`: `function M(this)` reads, `function M(ref this)` changes, `function M(own this) -> T` takes
  (see [Structures and Objects](Structures-and-Objects#methods)).

```okayscript run
function Grow(ref List<int> list, int n) {
    for (int i = 0; i < n; i++) {
        list.Push(i)
    }
}

function Sum(List<int> list) -> int {
    int total = 0
    for (unsigned long i = 0; i < list.Length(); i++) {
        total += list[i]
    }
    return total
}

function Consume(own List<int> list) {
    print(list.Length())
}                                  // list is cleaned up here

List<int> numbers = List<int>()
Grow(ref numbers, 5)
print(Sum(numbers))
Consume(own numbers)
print(LiveBlocks())
```

```output
10
5
0
```

```okayscript error=OS2048
module main

function Inc(ref int n) { n += 1 }

function main() {
    int a = 1
    Inc(a)
}
```

```text
main.okay:7:9: error OS2048: `Inc` changes this argument: write `ref` before it
        Inc(a)
            ^
```

```okayscript error=OS2006
module main

struct Point {
    public int x
    int y
}

function Show(Point p) {
    p.x = 5
}

function main() {
    Point p = Point { x = 1, y = 2 }
    Show(p)
}
```

```text
main.okay:9:5: error OS2006: `p` is a parameter: it can be read, not changed (`ref` lends it to be changed)
        p.x = 5
        ^
```

```okayscript error=OS2057
module main

function Keep(own string s) { print(s.AsStr()) }

function Use(string s) {
    Keep(own s)
}

function main() {
    string s = string("x")
    Use(s)
}
```

```text
main.okay:6:14: error OS2057: `s` is only lent here (a parameter without `own`): its value cannot move out of it
        Keep(own s)
                 ^
```

**Borrows are not types.** There is no `&T` type and no reference variable. A borrow exists only for the length of
the call that made it, so it cannot be put in a variable, a field, a list, a return value or a lambda that outlives
the call.

## Exclusive change

**Status: Implemented** on all three targets.

While a value is lent to be changed (`ref`), nothing else in the same call may use it. `Swap(ref a, ref a)` is refused;
two different elements or two different fields are allowed.

```okayscript error=OS2049
module main

function Swap(ref int a, ref int b) {
    int t = a
    a = b
    b = t
}

function main() {
    int x = 1
    Swap(ref x, ref x)
}
```

```text
main.okay:11:21: error OS2049: `x` is lent to be changed twice in this call
        Swap(ref x, ref x)
                        ^
```

One exception keeps code short: a number, `bool`, `char` or pointer read from the lent value as another argument is
allowed, because it is copied before the call (`list.Push(list.Length())`). An aggregate (a struct, an array, a
`string`) read that way is refused, unless it is a new struct, array or tuple literal that only reads: its parts are
copied into it before the call, so `s.items.Push(Item { n = s.count, at = s.here })` is allowed. Such a literal may read
names, fields, array items and List items (`xs[i]`, `xs.At(i)`, `xs.Get(i)`); with any other call in it, it is refused,
because that call could change the lent value first.

## ref results

**Status: Implemented** on all three targets.

A function may return `ref T`: a place inside one of its parameters, not a copy. The place must be used inside the same
statement (read, assigned, passed as `ref`, or used to call a method); it cannot be stored. `List.At(i)` and
`Map.At(key)` work this way, and so does `list[i] = v`.

- `function At(ref this, ...) -> ref T`: the place can be changed.
- `function Get(this, ...) -> ref T` (no `ref` parameter): the place can only be read (OS2006 if written).
- The place must be inside a `ref` parameter, a read parameter, memory behind a raw pointer in `unsafe`, or another
  `ref` result of those. A `ref` result into a local is refused (OS2061).

```okayscript run
struct Scores {
    public int[4] values

    public function At(ref this, unsigned long i) -> ref int {
        return values[i]
    }
    public function Get(this, unsigned long i) -> ref int {
        return values[i]
    }
}

Scores s = Scores { values = [1, 2, 3, 4] }
s.At(2) = 30
s.At(1) += 5
print(s.Get(2))
print(s.Get(1))
```

```output
30
7
```

```okayscript error=OS2061
module main

function Bad() -> ref int {
    int x = 5
    return x
}

function main() {
    print(Bad())
}
```

```text
main.okay:5:12: error OS2061: `x` is a local: it ends when the function returns, so a `ref` result cannot point into it
        return x
               ^
```

## Views of strings

**Status: Implemented** (round E5, design note 69, owner default 9; native compiler, all three targets).

A `string_view` taken from a `string` (`s.AsStr()`, `s.Slice(a, b)`, `s.Trim()`, the pieces of `s.Split(",")`, or `s`
itself where a `string_view` is wanted) points into the string's bytes. When the string grows its bytes may move to a
new block, and when it ends they are freed, so the compiler checks **the view rule**:

1. **A view cannot be used after its string changes.** Changing the string (`Append`, `Clear`, `=`, any `ref this`
   method), moving it, lending it with `ref`, or calling a lambda that captures it, ends every view of it: reading the
   view again is OS2155, until it is set again (`v = s.AsStr()`). In a loop, a view read in the loop whose string
   changes in it is OS2155 too (the next round would read it), and so is changing a string while a `foreach` walks it
   or its `Split` pieces.
2. **A view cannot be kept longer than its string** (OS2156): not in a variable declared outside the block of the
   string, not in the caller's places (a `ref` parameter, `this`) when the string is this function's own, not in a
   class object or a module variable (they can outlive any text), not when the string is a new value of the statement
   (`Make().AsStr()`), and not from a string inside a class object (any holder of the object can change it). A struct
   made from a class object whose only such fields are function values (owning lambdas that keep the object, as a
   router's handlers do) holds the object, not a view, and is allowed (since 2026-12-12, design note 211).
3. **A function returns only views of what its caller gave it** (OS2157): a `string_view` parameter, a string
   parameter (not given with `own`), a field of `this`. A view of its own local string, or of a new string, is refused.
   A thrown error follows the same rule (OS2157): `throw Fail($"line {n}")` with a `string_view` reason is refused,
   since the new string ends with the `throw` statement before any `catch` reads it; keep the reason static text, or
   give the error a `string`. (A view the error takes through a call on a struct variable, `r.Fail("..")`, is not
   refused yet.)
4. **A call cannot be given a view of a string it is also lent to change** (OS2155), and a function value that looks
   into a local string cannot be given away with `own` (OS2158).

Values that hold views follow the same rule: a struct or enum with a `string_view` field, `List<string_view>`, an
`Optional`, a lambda that captured a view. A call that returns a view is taken to look into every string and view it was
given (`First(s)` looks into `s`): simple and safe, though sometimes stricter than needed. Copy the text
(`string(v)`) to keep it past a change. Since round E6 a slice (`T[]`) is a view under the same rule: a slice of a
List cannot be used after the List changes, a slice is not kept longer than its array or List, and a function returns
only slices of what it was given (an array's items stay where they are, so changing them does not end its slices).

```okayscript run
string s = string("hello world")
string_view first = s.AsStr()[..5]
print(first)
s.Append("!")
first = s.AsStr()[..5]   // taken again after the change
print(first)
string kept = string(first)   // a copy of its own: no rule to follow
s.Clear()
print(kept)
```

```output
hello
hello
hello
```

```okayscript error=OS2155
string s = string("hello")
string_view v = s.AsStr()
s.Append(" world")
print(v)
```

```okayscript error=OS2157
function Name() -> string_view {
    string s = string("local")
    return s.AsStr()
}
print(Name())
```

## Module variables

**Status: Implemented** on all three targets.

A module variable (a variable written outside any function) starts as zeros or with a value known while compiling.
It cannot hold a value that needs cleanup (OS2060), with one exception: a class reference written `C?` (it starts as
`None` and is cleaned up when `main` ends). Keep a `List` or a `string` in `main` (or in the top-level code of a
program file, where any type works) and lend it with `ref`. A program file has no module variables of its own besides
`const` and `threadlocal` ones: its top-level variables are locals of its `main`.

```okayscript error=OS2060
module main

List<int> numbers

function main() {
}
```

```text
main.okay:3:11: error OS2060: a module variable cannot hold a List<int>: it needs cleanup, and only a reference to a class object (`T?`) can be a module variable (keep this in a function and lend it with `ref`)
    List<int> numbers
              ^
```

A module variable holding `C?` is still refused in a program that starts threads (OS2060).

## The heap: okay.mem

**Status: Implemented** on all three targets.

`okay.mem` (the file `okayscript/okay/mem.okay`) is the allocator, written in OkayScript. Its public names can be used
without an `import` (it is part of the prelude); write `import okay.mem` to call them as `mem.Alloc`. The functions that
hand out raw memory are `unsafe`:

| Function | What it does |
|---|---|
| `unsafe function Alloc(unsigned long size) -> ptr<unsigned char>` | `size` bytes (at least 1), 16-byte aligned, **not cleared**. Out of memory is a panic. |
| `unsafe function Free(ptr<unsigned char> p, unsigned long size)` | gives back a block; `size` must be the size it was allocated with. Free of a null pointer does nothing. |
| `unsafe function Realloc(ptr<unsigned char> p, unsigned long oldSize, unsigned long newSize) -> ptr<unsigned char>` | the same block if both sizes round to the same size class, else a new block with the first `min(oldSize, newSize)` bytes copied and the old one freed |
| `unsafe function CopyBytes(ptr<unsigned char> to, ptr<unsigned char> from, unsigned long n)` | copies n bytes; the two ranges must not overlap |
| `unsafe function MoveBytes(ptr<unsigned char> to, ptr<unsigned char> from, unsigned long n)` | copies n bytes when the ranges may overlap |
| `function LiveBlocks() -> long` | blocks handed out and not freed: 0 at the end of a program that cleaned up everything |
| `function LiveObjects() -> long` | class objects alive (debug builds; always 0 in release builds) |

How it works: blocks of up to 4096 bytes come from nine size classes (16 to 4096 bytes) with free lists, refilled from
1 MiB chunks taken from the operating system; a larger block is its own mapping and goes back to the system when freed.
The only system calls are `mmap`/`munmap` on Linux and `VirtualAlloc`/`VirtualFree` on Windows. Once a program starts
a thread, `Alloc` and `Free` take a spin lock; a program that never starts a thread pays nothing for that.

The heap does not track who owns a block: freeing twice, freeing with the wrong size, or using a block after freeing
it is undefined (the program may crash or read garbage). That is why these functions are `unsafe`; ordinary code uses
`string`, `List`, `Map`, `Box` and classes, which call them correctly.

```okayscript run
import okay.mem

unsafe function Fill(ptr<unsigned char> p, unsigned long n, unsigned char v) {
    for (unsigned long i = 0; i < n; i++) {
        p[i] = v
    }
}

unsafe {
    ptr<unsigned char> block = mem.Alloc(16)
    Fill(block, 16, 7)
    block = mem.Realloc(block, 16, 64)
    print(block[15])
    print(mem.LiveBlocks())
    mem.Free(block, 64)
}
print(mem.LiveBlocks())
```

```output
7
1
0
```

## Box

**Status: Implemented** on all three targets.

`Box<T>` holds one `T` on the heap with one owner. Moving a Box moves only its pointer. When the Box ends, its `T` is
cleaned up and the block is freed. A type that contains itself (a tree, a linked list) must go through a Box (a struct
or enum that contains itself directly is refused with OS2018).

| Member | What it does |
|---|---|
| `Box<T>(value)` | makes a Box holding `value` (moved in) |
| `function Get(this) -> ref T` | the T, to read, inside one statement (`b.Get().x`) |
| `function At(ref this) -> ref T` | the T, to change, inside one statement (`b.At().x = 5`) |
| `function Take(own this) -> T` | the T, moved out; the Box ends |

A long chain of Boxes (a million nodes) is cleaned up with a loop, not recursion, so it does not run out of stack.

```okayscript run
enum Tree {
    Leaf,
    Node(long value, Box<Tree> left, Box<Tree> right),
}

function Build(long lo, long hi) -> Tree {
    if (lo > hi) {
        return Tree.Leaf
    }
    long mid = (lo + hi) / 2
    return Tree.Node(mid, Box<Tree>(Build(lo, mid - 1)), Box<Tree>(Build(mid + 1, hi)))
}

function Sum(Tree t) -> long {
    match (t) {
        Leaf => return 0
        Node(v, l, r) => return v + Sum(l.Get()) + Sum(r.Get())
    }
}

function Work() {
    Tree t = Build(1, 100)
    print(Sum(t))
    print(LiveBlocks())
    Box<int> b = Box<int>(6)
    b.At() *= 7
    int plain = b.Take()
    print(plain)
}

Work()
print(LiveBlocks())
```

```output
5050
200
42
0
```

## unsafe and raw pointers

**Status: Implemented** on all three targets.

Raw pointers are for the standard library, for talking to the operating system and for C interop. Everything below
needs an `unsafe { ... }` block or an `unsafe` function; using it elsewhere is refused (OS2009):

| Operation | Meaning |
|---|---|
| `ptr<T>` | the type: an 8-byte address of a T. It can be declared anywhere; only the operations need `unsafe`. |
| `&x` | the address of a variable, field or element |
| `*p` | the T at p (read or write) |
| `p[i]` | the i-th T after p (no bounds check) |
| `p + n`, `p - n` | n T's further or back (the address moves by `n * SizeOf<T>()`) |
| `q - p` | two pointers of one type: how many T's `q` is after `p`, a `long` (negative when `q` is first). Both must point into one array (design note 116) |
| `p == q`, `!=`, `<`, `<=`, `>`, `>=` | two pointers of one type compared by address (no `unsafe` needed: nothing is read) |
| `ptr<void>` | a pointer to memory of no known type, as C's `void*`: kept, passed, compared and cast (`p as ptr<void>`, `v as ptr<T>`), but not read through, indexed or moved (OS2263) (design note 116) |
| `p as unsigned long`, `n as ptr<T>`, `p as ptr<U>` | casts between pointers and whole numbers, and between pointer types |
| calling an `unsafe` function | `unsafe function Poke(ptr<int> p) { ... }` |
| calling an `extern "C"` function or a C function pointer | see [Native Library Interoperability](Native-Library-Interoperability) |
| `CleanupAt(p)`, `CleanupAndFree(p, size)` | run the cleanup of the value p points at (and free its block): what `List` and `Box` use |

There is no `null` keyword: a null pointer is `0 as ptr<T>`. Nothing checks a pointer: reading through a null or
stale pointer crashes the program with a segmentation fault (no panic message), or reads garbage.

```okayscript run
struct Four {
    public int a
    public int b
    public int c
    public int d
}

unsafe function Poke(ptr<int> p, int v) {
    *p = v
}

int x = 5
unsafe {
    ptr<int> p = &x
    *p = 42
    Poke(p, *p + 1)
}
print(x)

var f = Four { a = 0, b = 0, c = 0, d = 0 }
unsafe {
    ptr<int> q = &f as ptr<int>
    for (int i = 0; i < 4; i++) {
        q[i] = (i + 1) * 10
    }
    ptr<int> last = q + 3
    print(*last)
    unsigned int v = 16909060
    ptr<unsigned char> bytes = &v as ptr<unsigned char>
    print(bytes[0])
}
print(f.b)
```

```output
43
40
4
20
```

```okayscript error=OS2009
module main

function main() {
    int x = 5
    ptr<int> p = &x
}
```

```text
main.okay:5:18: error OS2009: `&` needs an `unsafe` block
        ptr<int> p = &x
                     ^
```

**Untyped pointers and distances** (design note 116, 2026-12-09, native compiler). A `ptr<void>` holds an address
without saying what is there: a C library's `void* user`, a block before its type is known. There is no conversion by
itself in either direction: `p as ptr<void>` and `v as ptr<T>` are written out, in `unsafe`. `q - p` counts
elements, not bytes; for bytes, cast both to `ptr<unsigned char>` first.

```okayscript run
struct Handle {
    public ptr<void> data
    public long count
}

function SumInts(ptr<void> raw, long n) -> long {
    long total = 0
    unsafe {
        ptr<int> p = raw as ptr<int>
        for i in 0..n { total += p[i] }
    }
    return total
}

int[5] xs = [10, 20, 30, 40, 50]
unsafe {
    ptr<int> first = &xs[0]
    ptr<int> last = &xs[4]
    print(last - first)
    print(first - last)
    print((last as ptr<unsigned char>) - (first as ptr<unsigned char>))
    print(first < last)
    Handle h = Handle { data = first as ptr<void>, count = 5 }
    print(SumInts(h.data, h.count))
    print(h.data == (first as ptr<void>))
}
```

```output
4
-4
16
true
150
true
```

```okayscript error=OS2263
module untyped

function main() {
    int x = 5
    unsafe {
        ptr<void> v = &x as ptr<void>
        print(*v)
    }
}
```

```text
untyped.okay:7:15: error OS2263: reading or writing through it (`*p`) needs to know what the pointer points at, and a `ptr<void>` does not say: convert it first (`p as ptr<T>`)
            print(*v)
                  ^
```

**What `unsafe` does not change.** Inside `unsafe` the rest of the language is still checked: types, moves, `ref`
rules, bounds checks on arrays and slices. Only what goes through raw pointers is trusted. One trap: reading a value
that needs cleanup out of memory (`string s = *p`) makes a second owner of the same heap memory, and both will clean it
up. The collections are written to avoid this; your own `unsafe` code must too.

## Safe forms instead of pointers

**Status: Implemented** (round E8, 2026-12-05).

Most raw pointer code in ports from C++ is one of a few patterns, and each has a safe form that compiles to the same
machine code (`tests/same_code/safe_forms`, on all three targets):

| Pattern in `unsafe` code | Safe form |
|---|---|
| `ptr<T> p, unsigned long n` parameters read with `p[i]` | a slice `T[] items` (bounds checked; `foreach` needs no check per item) |
| `ptr<T> out` written with `out[0] = v` | a `ref T out` parameter |
| `ptr<T> out` with no length (C writes into a buffer) | a slice: the caller says how much room there is, and writing past it is a panic |
| `(&x as ptr<unsigned long>)[0]` to read a double's bits | `math.Bits(x)`, and `math.FromBits(b)` back |
| an `export "C"` wrapper that dereferences C's pointers | an [`export "C"` list](Native-Library-Interoperability#export-c-lists-a-c-interface-written-once): the pointers become places and slices, checked, in code the compiler writes |
| `Utf8Decode(p + i, n - i, &cp)` / `Utf8Encode(cp, out + w)` on bytes | `Utf8DecodeAt(bytes, i, ref cp)` / `Utf8EncodeAt(cp, out, w)` (okay.core) |
| `hash.Fnv1aBytes(p, n)` | `hash.Fnv1aBytes(bytes)`, on a slice |

```okayscript run
import okay.math

// The ridged-noise weight of engine.math.noise: a `ref` parameter where the port had a pointer to a local
function Combine(float n, ref float weight) -> float {
    float out = n * weight
    weight = math.Clamp(out * 2.0, 0.0, 1.0)
    return out
}

function Checksum(unsigned char[] bytes) -> unsigned int {
    unsigned int c = 0
    foreach (b in bytes) {
        c = (c << 5) +% c +% (b as unsigned int)
    }
    return c
}

float weight = 1.0
print(Combine(0.3, ref weight))
print(weight)
unsigned char[4] data = ['o', 'k', 'a', 'y']
print(Checksum(data))
print(Checksum(data[1..3]))
print(math.Bits(1.0))
```

```output
0.3
0.6
4108852
3628
4607182418800017408
```

The engine ports `engine/core/base64.okay`, `utf8.okay`, `rng.okay`, `checksum.okay` and `engine/math/vec3.okay`,
`bounds.okay`, `noise.okay` were moved to these forms in round E8: 457 lines in `unsafe` went to 61 (no `unsafe`
function is left; what stays is two adapters that give a `string_view`'s bytes to the CRC and Adler functions, four
hot loops of Base64 and UTF-8 that check the room once and then go through `s.Data()`, the slice's pointer, so they keep
their speed, and the bounding-box port's timing loop), with the same results bit for bit as the C++ originals. The library's functions that took pointers but were not marked `unsafe` (`Utf8Decode`, and the prelude's
`PanicSite`, `MainError`, `ClassLeakCheck` that compiled code calls) are now `unsafe function`s: safe code could call
them with any pointer.

## defer: code that runs when a block is left

**Status: Implemented** (round E8, 2026-12-05; native compiler, linux-x64, linux-arm64, windows-x64; also while
compiling; the script VM since 2026-12-10, design note 143: the same ways out and order, OS2184; OS2183, OS2186 for a
local view or a local holding a lambda, and OS2185 for a `ref string_view` parameter set again since design note 146,
and a `defer` in a `switch` case; since design note 192 also OS2185 for an `own` argument that moves a name a waiting
`defer` uses (or moves one from inside a `defer`) and OS2186 for a pattern's name taken out of a struct `T?`; a `ref`
local is not in script files yet, and the VM says so).

`defer statement` runs the statement at every way out of the block it is written in: its end, `return`, `break`,
`continue` and an error that leaves it, the latest `defer` first, mixed in that order with the cleanup of the block's
own values. It is for things the language does not clean up by itself: a block from `mem.Alloc`, a C handle, a counter
to put back. (Values that own something already clean up by themselves.) A panic ends the program without running
them.

```okayscript run
import okay.mem

enum ReadError { TooShort }

function FirstByte(unsigned long size, unsigned char fill) -> long throws ReadError {
    unsafe {
        ptr<unsigned char> block = mem.Alloc(size)
        defer mem.Free(block, size)
        if (size < 4) { throw ReadError.TooShort }
        for i in 0..size {
            block[i] = fill
        }
        return block[0] as long
    }
}

function Steps() {
    defer print("Steps left")
    for i in 0..3 {
        defer print($"round {i} ends")
        if (i == 1) { continue }
        print($"round {i}")
    }
}

print(FirstByte(16, 7) catch -1)
print(FirstByte(2, 7) catch -1)
print(mem.LiveBlocks())
Steps()
```

```output
7
-1
0
round 0
round 0 ends
round 1 ends
round 2
round 2 ends
Steps left
```

The statement is checked where it is written (each name it uses must be set there), and runs later with the
variables' values at that time (a `return`'s value is worked out first). So that what it uses is still there when it
runs, the compiler refuses:

| Code | Refusal |
|---|---|
| OS2183 | a `defer` that is not directly in a block (`if (c) defer f()`: it would run at once); a declaration or a `defer` as its statement |
| OS2184 | a `return`, `throw`, `break` or `continue` that would leave the deferred statement, or a `try` whose error would (a `try { } catch` inside it is allowed) |
| OS2185 | moving a variable the `defer` uses before its block ends, or moving one inside the deferred statement; setting a view parameter it uses |
| OS2186 | using a name that points into another variable (a `match` or `is` name, a `ref` local), a view (`string_view`, a slice, a struct holding one; a view parameter is allowed) or a lambda that borrows names |

```okayscript error=OS2185
function Take(own List<long> l) -> unsigned long { return l.Length() }
List<long> l = List<long>()
defer print(l.Length())
print(Take(own l))
```

```text
main.okay:4:16: error OS2185: `l` is used by the `defer` on line 3, which runs when its block ends: its value cannot move out before then
    print(Take(own l))
                   ^
```

## Classes: shared objects with reference counts

**Status: Implemented** on all three targets (design note section 38).

A `class` is a type whose values are **references** to one object on the heap. Copying a reference adds one to the
object's count; a reference that ends takes one away; when the count reaches zero the object's destructor runs, its
fields are cleaned up and its block is freed. There is no tracing garbage collector.

- A class reference is 8 bytes and never empty. A reference that may be missing is written `C?` (see
  [Weak fields](#weak-fields) and [Structures and Objects](Structures-and-Objects#optional-values)).
- `C(args)` makes an object (its constructor runs, as for a struct). `C { field = value }` also makes one, without it.
- A read parameter (and every method's `this`) borrows the reference without changing the count, so calling a method
  costs a pointer argument. A borrowed reference that is kept (stored, returned, captured) is counted then.
- Fields can be changed through any reference, also through a read parameter: an object is shared on purpose.
- `==` and `!=` compare which object (unless the class has an `Equals` method).
- Returning a local or passing with `own` moves the reference (no count change).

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

function HitTwice(Counter c) {
    c.Hit()
    c.Hit()
}

function Run() {
    Counter a = Counter(1)
    Counter b = a          // the same object: two references
    b.Hit()
    HitTwice(a)
    print(a.hits)          // 13: every reference sees the change
    print(a == b)
    Counter d = Counter(2)
    d = Counter(3)         // object 2 has no reference left: its destructor prints 210
    print(mem.LiveObjects())
}                          // object 3 (310), then object 1 (113)

Run()
print(mem.LiveObjects())
print(mem.LiveBlocks())
```

```output
13
true
210
2
310
113
0
0
```

**How an object stays alive while it is used.** A borrowed reference is safe while some count holds the object.
Anything that could be replaced by the code a statement runs (an object reached through a field of another object, a
`ref` parameter, a `match` name, a `foreach` item) is **pinned**: counted until the statement ends. A place inside an
object that is lent to a call, matched or walked by `foreach` marks the object "busy", and so does a `string_view` or
slice argument made from such a place (`Show(d.text.AsStr(), d)`, since 2026-12-08); replacing that place in the
meantime is a panic, never a use after free:

```text
panic: a place inside this object is replaced while a call, match or foreach uses it (the object is reached twice)
```

The checker refuses the one case a pin cannot cover: a variable lent with `ref` to a call, and the same variable used
to reach an object in that call (OS2049).

**Threads.** An ordinary class's count is not atomic, so its objects cannot go to another thread (OS2082, OS2083).
A `shareable class` counts with atomic operations and may; its fields must be safe to share (OS2097) and are set only in
the constructor (OS2098). See [Multithreading and Async](Multithreading-and-Async#shareable-classes).

**Cost.** A class object has a 16-byte header (strong count, weak count, busy word); in a debug build 8 more bytes
point at the record of the place that made it (for the leak report). A program that uses no class compiles to the same
bytes as before classes existed.

## Weak fields

**Status: Implemented** on all three targets.

A field marked `weak` holds a class reference that does not count. Reading it gives `C?`: `Has(object)` while the
object is alive, `None` once it has ended. It is set with `=` from a `C` or a `C?`. Weak fields are how cycles (a
child pointing back at its parent) are written without leaking.

- `weak` goes only with a class type (OS2096).
- A weak field has no starting value (it starts empty) and cannot be lent with `ref` (OS2096).
- Weak fields work in structs too; such a struct then needs cleanup.

```okayscript run
import okay.mem

class Node {
    public long id
    public weak Node parent
    List<Node> children

    public constructor(long i) {
        id = i
    }
    public function Add(Node c) {
        children.Push(c)
        c.parent = this
    }
    destructor() {
        print(id)
    }
}

function ParentId(Node n) -> long {
    match (n.parent) {
        Has(p) => return p.id
        None => return -1
    }
}

Node leaf = Node(3)
{
    Node root = Node(1)
    Node mid = Node(2)
    root.Add(mid)
    mid.Add(leaf)
    print(ParentId(leaf))
    print(mem.LiveObjects())
}                            // root ends, then mid: leaf is still held here
print(ParentId(leaf))
```

```output
2
3
1
2
-1
3
```

## The leak report

**Status: Implemented** (debug builds only) on all three targets.

Two objects that hold each other with ordinary (strong) references keep each other alive forever: a cycle. In a debug
build, a program that makes class objects checks at the end of `main` how many are still alive. If any are, it writes
a report to **standard error**, with the class and the place (file, line, column) that made them, and then ends as it
would have (the exit code is not changed). Release builds count nothing and print nothing.

```okayscript run
class Person {
    string name
    public Person? friend

    public constructor(string_view n) {
        name = string(n)   // its own copy: a class object cannot keep a view (the view rule)
    }
}

Person a = Person("Ann")
Person b = Person("Bob")
a.friend = Optional<Person>.Has(b)
b.friend = Optional<Person>.Has(a)
print("end of main")
```

```output
end of main
```

Standard error of the debug build:

```text
leak check: 2 class object(s) still alive at the end of main (a cycle of strong references? make one side `weak`)
  1 Person made at main.okay:10:12
  1 Person made at main.okay:11:12
```

The fix is to make one side `weak` (for example `weak Person friend`), or to cut the link by hand before the objects
are dropped (`a.friend = Optional<Person>.None`). The report covers class objects only; heap blocks of `string`,
`List` and others are counted by `LiveBlocks()`, which a program can print itself.

## What panics

A **panic** is how a compiled program stops on a bug. It prints `panic: <message>` and a stack trace to standard error
and ends the whole process with exit code **70**. A panic is not an error value: no `catch` sees it. Memory-related
panics:

| Message | When |
|---|---|
| `index out of bounds (index 5, length 3)` | an array, slice, `string_view` or `List` index past the end |
| `string slice not on a character boundary (range 0..2, length 3)` | a `string_view` slice that cuts a UTF-8 character |
| `Pop on an empty List`, `RemoveLast on an empty List` | `List.Pop()` or `List.RemoveLast()` with no items |
| `the Map has no such key` | `Map.Get(key)` / `Map.At(key)` for a missing key |
| `a place inside this object is replaced while a call, match or foreach uses it (the object is reached twice)` | the class "busy" check above |
| ``the constructor of Machine did not set `main` (a reference to a class object is never empty)`` | a constructor that left a class-reference field unset |
| `out of memory` | `okay.mem` could not get more memory from the operating system |
| `this slot of the Map is empty` | `Map.KeyAt(s)` / `Map.ValueAt(s)` of a slot that holds nothing |
| `integer overflow in int addition` (and the other operations) | debug builds only; see [Data Types and Variables](Data-Types-and-Variables) |

```okayscript panic
List<int> list = List<int>()
list.Push(1)
list.Push(2)
list.Push(3)
print(list[3])
```

```text
panic: index out of bounds (index 3, length 3)
  at okay.collections.List<int>.Get (okay/collections.okay:89:9)
  at main (main.okay:5:11)
```

A stack overflow (very deep recursion) is a panic on **linux-x64** (since 2026-12-04): `panic: stack overflow: the
calls went too deep (does a function call itself without end?)`, then the function that ran out (at its first row of
code: the exact place in it depends on where the stack started), `...`, and the call that began the deep calls (in
`main`, or in the function a thread was spawned with), exit code 70. On a spawned thread the first line says `panic in
thread N:`. How: okay.core gives each thread a small stack of its own for a SIGSEGV handler (`sigaltstack`) at the start
of `main` and of every spawned thread; a SIGSEGV that is not at the stack pointer (a bad pointer in `unsafe` code) still
ends the program as before (exit status 139). With mutual recursion (`A` calls `B` calls `A`) the first frame may name
either function.

On **linux-arm64** and **windows-x64** a stack overflow is not a panic yet: the system ends the program (SIGSEGV, exit
status 139, on Linux; a stack overflow exception on Windows) and no message. The handler must be a function the system
can call (an `export "C"` one), which linux-arm64 executables cannot have yet; Windows would need a vectored exception
handler. On Linux, threads started with `spawn` have 1 MiB stacks with a 1 MiB no-access guard area below them; on
Windows the system gives each thread its stack and guard page. A single frame larger than the guard (over 1 MiB of
locals) could jump over it, as OkayCodegen does not probe the stack on Linux.

```okayscript panic
function Deeper(long n) -> long {
    return Deeper(n + 1) + 1
}

print(Deeper(0))
```

```text
panic: stack overflow: the calls went too deep (does a function call itself without end?)
  at program.Deeper (main.okay:2:21)
  ...
  at main (main.okay:5:7)
```

## What is not checked yet

These are real gaps. Code that runs into them compiles and may misbehave.

- **Raw pointer code** is trusted, including a copy of a value that needs cleanup out of memory.
- **Stack overflow** gives no message (above).
- A nested struct field of a class object that holds a class reference is not checked after the constructor (only the object's
  own class fields are).

## Planned

Not in the compiler today; each is described in the design note `docs/scripting/okayscript_systems_design.md`:

- **Allocators as values** (`interface Allocator`, `List<T, A: Allocator = Global>`, arenas) and `TryAlloc`/`TryAdd`
  that return an error instead of panicking on out of memory (section 3.3). Today there is one global allocator.
- **A debug allocator** that fills new and freed blocks with marker bytes and keeps freed blocks out of reuse for a
  while, to catch `unsafe` mistakes (section 3.3; listed as not done in 22.6).
- **`--deny-unsafe`**, an option that makes a package refuse `unsafe` (section 3.1 rule 7). `okayscript build` has no
  such option.
- **`volatile` reads and writes and CPU instructions (`okay.arch`)** inside `unsafe` (section 3.1 rule 7). `volatile` is
  not a word of the language today.
- **A message for stack overflow** (section 3.2 plans a guard page reported by the panic handler; today the process
  just ends with a segmentation fault).

## Sources

- Design: `docs/scripting/okayscript_systems_design.md` sections 3 (memory model), 22 (ownership, heap, collections),
  30.6 (threads and memory), 38 (classes).
- Compiler: `okayscript/native/src/Check.cpp` (moves, borrows, error codes; `DeferStmt`, round E8),
  `okayscript/native/src/Lower.cpp` (drop flags, cleanup code, counts; a `defer` is an entry of the cleanup list,
  `kDefer`). Design note section 72 (round E8: `defer`, the safe forms).
- Standard library: `okayscript/okay/mem.okay` (the heap, `Box`, `LiveBlocks`, `LiveObjects`),
  `okayscript/okay/core.okay` (`ClassLeakCheck`).
- Tests: `okayscript/native/tests/run/own_*.okay`, `heap_box_tree.okay`, `class_*.okay`, `pointers.okay`,
  `pointer_arith.okay`, `defer_*.okay`; `tests/same_code/safe_forms`; `tests/panic/` (with `.err` files); `tests/bad/` (with `.err` files: the exact first error
  line of every refusal).
