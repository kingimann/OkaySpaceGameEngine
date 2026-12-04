# Structures and Objects

OkayScript has two ways to group data. A **struct** is a value: it lives where it is declared (on the stack, inside
another value, in an array), and assigning it copies it (or moves it, if it owns heap memory). A **class** is a shared
object on the heap that is reached through counted references. Both can have methods, an `Init` method that makes a
value, a `Cleanup` method that runs when it ends, operators and interfaces. **Enums** name a fixed set of cases, which
may carry data, and `match` takes them apart. **Generics** write a type or function once for many types; **interfaces**
describe what a type can do and allow calls through a value whose exact type is known only while the program runs.

Everything on this page is about module files (compiled by `okayscript build`) and is **Implemented** on linux-x64,
linux-arm64 and windows-x64 unless a section says otherwise.

## Contents

- [Structs](#structs)
- [Field starting values](#field-starting-values)
- [Methods](#methods)
- [Init: making a value](#init-making-a-value)
- [Cleanup](#cleanup)
- [Layout and size](#layout-and-size)
- [Enums](#enums)
- [Enums with data](#enums-with-data)
- [match](#match)
- [Optional values](#optional-values)
- [Generics](#generics)
- [Interfaces](#interfaces)
- [Constraints: generics with interfaces](#constraints-generics-with-interfaces)
- [is and as](#is-and-as)
- [Operators](#operators)
- [Classes](#classes)
- [Shareable classes](#shareable-classes)
- [Visibility across modules: public](#visibility-across-modules-public)
- [Not done yet](#not-done-yet)
- [Sources](#sources)

## Structs

**Status: Implemented.**

A struct declaration lists its fields, one per line (or separated by `;` on one line). A field is written type first,
as variables are. A **struct literal** `Name { field = value, ... }` makes a value; every field must be given unless it
has a [starting value](#field-starting-values) (OS2010 otherwise). Fields are read and changed with `.`.

```okayscript run
module main

struct Vec2 {
    f64 x
    f64 y
}

struct Rect { Vec2 min; Vec2 max }

f64 Area(Rect r) {
    return (r.max.x - r.min.x) * (r.max.y - r.min.y)
}

void main() {
    Vec2 a = Vec2 { x = 1.0, y = 2.0 }
    var b = Vec2 { x = 4.0, y = 6.0 }      // `var`: the type comes from the value
    Rect r = Rect { min = a, max = b }
    print(Area(r))
    Rect c = r                               // a copy
    c.max.x = 10.0
    print(r.max.x)
    print(c.max.x)
}
```

```output
12.0
4.0
10.0
```

A struct literal must set every field that has no starting value:

```okayscript error=OS2010
module main

struct Vec2 {
    f64 x
    f64 y
}

void main() {
    Vec2 v = Vec2 { x = 1.0 }
}
```

```text
main.okay:9:14: error OS2010: field `y` of Vec2 is not set (and has no starting value)
        Vec2 v = Vec2 { x = 1.0 }
                 ^
```

Rules:

- A struct cannot contain itself directly (OS2018); use a `Box<T>`, a `List<T>` or a class for recursive data.
- A struct field cannot be a slice (`T[]`, OS2011) or a borrow; it can be an array (`i32[4]`), another struct, an enum,
  a `str`, a raw pointer, a function value, a `String`, a `List`, a `Box`, an interface value or a class reference.
- A struct that holds a value that needs cleanup (a `String`, a `List`...) needs cleanup itself, so it **moves**
  instead of being copied (see [Memory Management](Memory-Management#moves)).
- Structs are compared with `==` only if they have an `Equals` method ([Operators](#operators)).

## Field starting values

**Status: Implemented.**

A field may have a starting value: `i32 hp = 100`. It is used by `T()`, by `T(args)` (before `Init` runs), by a struct
literal that leaves the field out, and by arrays and module variables that start without a value. The value is worked
out where it is needed, in the struct's own module, so it may name that module's constants.

```okayscript run
module main

const BASE = 40

struct Stats {
    i32 hp = BASE + 60
    f32 speed = 2.5
    bool alive = true
    str name = "nobody"
    i64 kills
}

void main() {
    Stats a = Stats()
    print(a.hp)
    print(a.name)
    print(a.kills)
    Stats b = Stats { hp = 5, name = "bob", kills = 3 }
    print(b.hp)
    print(b.speed)
    Stats[3] many
    print(many[2].hp)
}
```

```output
100
nobody
0
5
2.5
100
```

In `T()`, arrays and module variables, a field without a starting value starts as zeros (0, `false`, an empty `str`,
a null pointer), when its type allows zeros. A struct literal must still name it.

## Methods

**Status: Implemented.**

A method is a function written inside a struct. Its first parameter is `this`, the value the method is called on, in
one of three modes (the same as other parameters, see [Memory Management](Memory-Management#parameter-modes-read-ref-and-own)):

| Written | Meaning |
|---|---|
| `T Name(this, ...)` or `T Name(...)` | reads the value; changing a field is refused (OS2006) |
| `T Name(ref this, ...)` | may change the value's fields |
| `T Name(own this, ...)` | takes the value (it moves into the method) |

Inside a method, fields and other methods are named on their own (`hp`, `Heal(5)`); `this` names the whole value.
A method is called with `value.Name(args)`. Calls work on variables, fields, array elements, `ref` results and new
values (`MakeList().Length()`). A `ref this` method called on a variable changes that variable; the call site does not
write `ref`.

```okayscript run
module main

struct Counter {
    i32 hits
    i32 misses

    void Hit(ref this) { hits++ }
    void Miss(ref this, i32 n) {
        misses += n
    }
    i32 Total() { return hits + misses }
    Counter Reset(own this) {
        return Counter { hits = 0, misses = 0 }
    }
}

struct Pair {
    Counter left
    Counter right
}

void main() {
    var p = Pair { left = Counter { hits = 0, misses = 0 }, right = Counter { hits = 5, misses = 1 } }
    p.left.Hit()
    p.left.Hit()
    p.right.Miss(3)
    print(p.left.Total())
    print(p.right.Total())
    Counter c = p.right.Reset()
    print(c.Total())
}
```

```output
2
9
0
```

```okayscript error=OS2006
module main

struct Counter {
    i32 hits
    void Hit(this) { hits++ }
}

void main() {
    Counter c = Counter { hits = 0 }
    c.Hit()
}
```

```text
main.okay:5:22: error OS2006: this method borrows `this` to read: write `ref this` to change it
        void Hit(this) { hits++ }
                         ^
```

`this` exists only in methods (a parameter named `this` elsewhere is OS2055; the word used in a plain function is an unknown name, OS2001). There is no function overloading: two methods (or two functions) of one name
are refused (OS2004); give them different names, or use [default argument values](Functions-and-Control-Flow).

## Init: making a value

**Status: Implemented.**

- `T()` on a struct without `Init` makes a value from zeros and the field starting values. It is refused when the type
  cannot start as zeros (OS2054), for example a struct holding an interface value, a function value or a class
  reference without `?`.
- A method written exactly `void Init(ref this, ...)` makes `T(args)` possible: the value starts from zeros and the
  starting values, then `Init` runs with the arguments. Once a struct has `Init`, every `T(...)` calls it, so `T()`
  needs an `Init` without parameters (OS2005 otherwise: "`Account.Init` takes 2 arguments, got 0"). A wrong shape of
  `Init` is OS2046. `T(args)` on a struct without `Init` is OS2005.
- A struct literal (`T { ... }`) does not run `Init`; it must set every field that has no starting value (OS2010),
  even one that could be zero.
- `Init` cannot throw an error (OS2095): write a function that makes the value and throws.
- For built-in types, `i32()` is 0, `bool()` is `false`, and so on.

```okayscript run
module main

struct Account {
    str owner
    i64 cents = 0
    i32 version = 1

    void Init(ref this, str who, i64 start) {
        owner = who
        cents = start
    }
    void Deposit(ref this, i64 amount) {
        cents += amount
    }
}

void main() {
    Account a = Account("Ann", 500)
    a.Deposit(250)
    print(a.owner)
    print(a.cents)
    print(a.version)
    print(i32())
}
```

```output
Ann
750
1
0
```

```okayscript error=OS2005
module main

struct P {
    i32 x
}

void main() {
    P p = P(5)
}
```

```text
main.okay:8:11: error OS2005: `P()` makes a value that starts as zeros and takes no arguments (P has no Init method)
        P p = P(5)
              ^
```

## Cleanup

**Status: Implemented.**

A method written exactly `void Cleanup(ref this)` runs by itself when the value ends: at the end of its variable's
block, when its variable is given a new value, or when the object's last reference ends (for a class). It is never
called by hand (OS2045). After it, the fields are cleaned up in the order they are declared. The full rules are on
[Memory Management](Memory-Management#cleanup-when-a-value-ends).

## Layout and size

**Status: Implemented.**

A struct's fields are laid out in the order they are written, each at an offset that is a multiple of its alignment
(for a number, its size; for a struct or array, the largest alignment inside it), and the size is rounded up to the
largest alignment, as C does on the same machine. `SizeOf<T>()` is the
size in bytes, a constant known while compiling; `NeedsCleanup<T>()` says whether the type needs cleanup.

```okayscript run
module main

struct Mixed {
    u8 a
    i64 b
    bool c
    i16 d
    u32 e
}

void main() {
    var m = Mixed { a = 255, b = -1, c = true, d = -300, e = 4000000000 }
    unsafe {
        u64 base = &m as u64
        print((&m.b as u64) - base)
        print((&m.c as u64) - base)
        print((&m.d as u64) - base)
        print((&m.e as u64) - base)
    }
    print(SizeOf<Mixed>())
    print(NeedsCleanup<Mixed>())
    print(NeedsCleanup<String>())
}
```

```output
8
16
18
20
24
false
true
```

A struct's layout is the C layout for structs of numbers, bools and pointers, which is what
[Native Library Interoperability](Native-Library-Interoperability) relies on. An array field (`i32[3]`) is laid out
inline. One array type may hold at most 1 MiB.

## Enums

**Status: Implemented.**

A plain enum names a set of whole-number cases. Cases count up from 0, or from a value given with `=`. The number type
under it is chosen by the compiler, or written after a colon (`enum Small : u8`). A value that does not fit the type is
OS2003.

- A case is written `Color.Red`; inside `match` and `case` the enum name may be left out.
- `==` and `!=` compare plain enums. `as` turns one into a whole number (`Color.Blue as i32`); the other way is refused
  (OS2016): name a case.
- `switch` works on plain enums (see [Functions and Control Flow](Functions-and-Control-Flow)).
- A plain enum can start as zeros only if one case is 0 (OS2054 otherwise).

```okayscript run
module main

enum Color { Red, Green = 5, Blue }

enum Small : u8 { A, B, C = 200 }

str Name(Color c) {
    switch (c) {
        case Color.Red: return "red"
        case Color.Green: return "green"
        default: return "other"
    }
}

void main() {
    Color c = Color.Blue
    print(Name(c))
    print(c as i32)
    print(Small.C as u8)
    print(c == Color.Blue)
    print(SizeOf<Small>())
}
```

```output
other
6
200
true
1
```

## Enums with data

**Status: Implemented.**

A case may carry values: `Circle(f64 r)`. Such an enum is laid out as the tag (which case it is) followed by room for
the largest case. Values are made with `Shape.Circle(2.0)`; a case with data must be given its values (OS2005). Enums
with data cannot be compared with `==` (OS2012): use `match`. An enum that holds a value that needs cleanup needs
cleanup itself. A recursive enum goes through `Box<T>` (see [Memory Management](Memory-Management#box)).

Generic enums work the same way: `enum Maybe<T> { Some(T value), Nothing }`.

## match

**Status: Implemented.**

`match (value) { pattern => result ... }` picks the first arm whose pattern fits. It works on enums (plain, with data,
generic), whole numbers, chars, bools and strs. An arm's right side is one statement or a `{ }` block.

Patterns:

| Pattern | Fits |
|---|---|
| `Circle(r)` or `Shape.Circle(r)` | that case; `r` names its data (borrowed, read-only) |
| `Rect(w, _)` | `_` ignores one value |
| `Pair(p, true)` | a value inside a case can be a literal |
| `5`, `'x'`, `"alpha"`, `true` | that value |
| `_` | anything |
| `pattern if condition` | the pattern, and only when the condition is true (a guard) |

The checker proves two things:

- **Every value has an arm** (OS2050, which names the missing cases). A match on numbers or strs needs `_`.
- **Every arm can be reached** (OS2051).

```okayscript run
module main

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
    Shape[4] all = [Shape.Circle(2), Shape.Rect(3, 3), Shape.Rect(2, 5), Shape.Dot]
    i64 sum = 0
    foreach (s in all) {
        sum += Area(s)
    }
    print(sum)
    match (sum) {
        31 => print("thirty-one")
        _ => print("something else")
    }
    str word = "beta"
    match (word) {
        "alpha" => print(1)
        "beta" => {
            print(2)
            print("found beta")
        }
        _ => print(3)
    }
}
```

```output
31
thirty-one
2
found beta
```

```okayscript error=OS2050
module main

enum Shape {
    Circle(i64 r),
    Rect(i64 w, i64 h),
    Dot
}

i64 Area(Shape s) {
    match (s) {
        Circle(r) => return r
        Dot => return 0
    }
}

void main() {
    print(Area(Shape.Dot))
}
```

```text
main.okay:10:5: error OS2050: this `match` does not cover Shape.Rect
        match (s) {
        ^
```

A name bound by a pattern borrows the data; it cannot be moved out (OS2057). To take data out of an enum, match on a
value you own and copy what does not need cleanup, or restructure the data so the owner can give it up
(`Box.Take`, `List.Pop`).

## Optional values

**Status: Implemented** (`T?` and `match`); `??`, `?.` are **Planned**.

`T?` is a value that may be missing. It is the standard library's enum `Optional<T>` with two cases, `None` and
`Has(T value)`. Make one with `Optional<T>.Has(v)` or `Optional<T>.None`; read it with `match`. Class references that
may be missing, `weak` fields and `as` all use it.

```okayscript run
module main

i32? Find(i32[] xs, i32 want) {
    for (u64 i = 0; i < xs.length; i++) {
        if (xs[i] == want) {
            return Optional<i32>.Has(i as i32)
        }
    }
    return Optional<i32>.None
}

void Show(i32? r) {
    match (r) {
        Has(i) => print(i)
        None => print("missing")
    }
}

void main() {
    i32[4] xs = [5, 6, 7, 8]
    Show(Find(xs, 7))
    Show(Find(xs, 9))
}
```

```output
2
missing
```

The design's shorter forms, `a ?? b` (a value or a default) and `a?.b` (a field only when present), are not in the
compiler (stage 4 of the design note lists them); `??` is refused by the parser (OS1002).

## Generics

**Status: Implemented.**

A function, struct or enum can take type parameters in `< >`. The compiler makes one copy per distinct list of type
arguments ("monomorphization"), so a generic costs nothing at run time. Type arguments are worked out from the
arguments, from the type the value goes to, and from `Init`'s parameters; write them when they cannot be
(`Zero<i32>()`, OS2053 otherwise). A wrong number of type arguments is OS2056.

Each copy is checked on its own: `Max<T>` that uses `>` works for numbers and chars, and `Max<bool>` is refused at the
call that makes it (OS2012, naming the copy). To check a generic once, against a set of methods, give it a
[constraint](#constraints-generics-with-interfaces).

```okayscript run
module main

T Max<T>(T a, T b) {
    if (a > b) {
        return a
    }
    return b
}

struct Pair<A, B> {
    A first
    B second

    Pair<B, A> Swapped() {
        return Pair<B, A> { first = second, second = first }
    }
}

enum Maybe<T> { Some(T value), Nothing }

T Or<T>(Maybe<T> m, T other) {
    match (m) {
        Some(v) => return v
        Nothing => return other
    }
}

T Sum<T>(T[] xs) {
    T total = T()
    foreach (x in xs) {
        total += x
    }
    return total
}

void main() {
    print(Max(3, 7))
    print(Max<i64>(10, -2))
    print(Max('a', 'z'))
    var p = Pair<i32, str> { first = 1, second = "one" }
    var q = p.Swapped()
    print(q.first)
    print(Or(Maybe.Some(42), 0))
    print(Or(Maybe<i64>.Nothing, 9))
    f64[2] b = [0.5, 0.25]
    print(Sum(b))
    print(SizeOf<Pair<i32, str>>())
}
```

```output
7
10
z
one
42
9
0.75
24
```

Not in the language: `const` generic parameters (`T[N]` for any N), generic interfaces, and a generic function used as
a value (OS2011: wrap a call in a lambda).

## Interfaces

**Status: Implemented** (default method bodies, `extend`, generic interfaces and interface inheritance are not).

An interface lists methods without bodies. A struct (or class) says which interfaces it implements after a colon, and
must have each method with the same `this` mode, parameters and result (OS2063).

A variable whose type is an interface holds **any** struct that implements it, and its method calls go through a table
of functions chosen while the program runs ("dynamic dispatch"). The interface value **owns** its struct in a heap
block of its own (so the struct's `Cleanup` runs when the interface value ends). Given to a read parameter, a struct is
only looked at, with no heap block.

```okayscript run
module main

interface Shape {
    f64 Area(this)
    void Grow(ref this, f64 by)
}

interface Named {
    str Name(this)
}

struct Circle : Shape, Named {
    f64 r
    f64 Area(this) { return 3.0 * r * r }
    void Grow(ref this, f64 by) { r = r + by }
    str Name(this) { return "circle" }
}

struct Square : Shape {
    f64 side
    f64 Area(this) { return side * side }
    void Grow(ref this, f64 by) { side = side + by }
}

f64 Total(List<Shape> shapes) {
    f64 t = 0.0
    for (u64 i = 0; i < shapes.Length(); i++) {
        t = t + shapes[i].Area()
    }
    return t
}

Shape Make(bool round) {
    if (round) {
        return Circle { r = 1.0 }
    }
    return Square { side = 3.0 }
}

void main() {
    List<Shape> shapes = List<Shape>()
    shapes.Push(Circle { r = 1.0 })
    shapes.Push(Square { side = 2.0 })
    shapes.Push(Make(false))
    print(Total(shapes))
    shapes.At(0).Grow(1.0)
    print(Total(shapes))
}
```

```output
16.0
25.0
```

Rules and limits:

- Interface methods take `this` or `ref this`, never `own this` (OS2063), and cannot throw (OS2095).
- An interface value has no zero, so a struct holding one cannot be made with `T()` (OS2054).
- A struct that does not say `: Shape` cannot be used as a Shape (OS2062), even if it has the methods.
- Not done: default method bodies, `extend` (adding an interface to an existing type), generic interfaces, an interface
  that extends another, and a generic struct that implements an interface (each OS2011).

## Constraints: generics with interfaces

**Status: Implemented.**

`T: Shape` (or `T: Shape + Named`) on a type parameter means "any type that implements these interfaces". The generic
is checked once, with `T` having only the interfaces' methods (OS2010 for any other), and each copy is compiled with
direct calls (no table): "static dispatch". A type argument that does not implement the interfaces is OS2062.
Constraints work on generic functions and generic structs.

```okayscript run
module main

interface Shape {
    f64 Area(this)
}

interface Named {
    str Name(this)
}

struct Circle : Shape, Named {
    f64 r
    f64 Area(this) { return 3.0 * r * r }
    str Name(this) { return "circle" }
}

struct Square : Shape {
    f64 side
    f64 Area(this) { return side * side }
}

f64 AreaOf<T: Shape>(T s) {
    return s.Area()
}

str Describe<T: Shape + Named>(T s) {
    return s.Name()
}

struct Pair<T: Shape> {
    T a
    T b
    f64 Sum(this) { return a.Area() + b.Area() }
}

void main() {
    print(AreaOf(Circle { r = 2.0 }))
    print(AreaOf(Square { side = 1.5 }))
    print(Describe(Circle { r = 1.0 }))
    Pair<Square> p = Pair<Square> { a = Square { side = 1.0 }, b = Square { side = 2.0 } }
    print(p.Sum())
}
```

```output
12.0
2.25
circle
5.0
```

```okayscript error=OS2062
module main

interface Shape {
    f64 Area(this)
}

struct Rock {
    f64 weight
}

f64 AreaOf<T: Shape>(T s) {
    return s.Area()
}

void main() {
    print(AreaOf(Rock { weight = 1.0 }))
}
```

```text
main.okay:11:15: error OS2062: Rock does not implement Shape, which AreaOf needs of `T` (used at main.okay:16:11)
    f64 AreaOf<T: Shape>(T s) {
                  ^
```

## is and as

**Status: Implemented.**

On an interface value:

- `x is Circle` is `true` when x holds a Circle.
- `if (x is Circle c) { ... }` also names it: `c` reads the struct inside (only inside that `if`).
- `x as Circle` gives a `Circle?`: `Has(copy)` or `None`. `as` is refused for a struct that needs cleanup (OS2065: it
  would copy it); use `if (x is T name)` for those.

```okayscript run
module main

interface Shape {
    f64 Area(this)
}

struct Circle : Shape {
    f64 r
    f64 Area(this) { return 3.0 * r * r }
}

struct Label : Shape {
    String text
    f64 Area(this) { return 0.0 }
}

void Look(Shape s) {
    if (s is Label l) {
        print(l.text.AsStr())
    }
    Circle? c = s as Circle
    match (c) {
        Has(v) => print(v.r)
        None => print("not a circle")
    }
}

void main() {
    Shape one = Circle { r = 2.0 }
    Shape two = Label { text = String("hello") }
    print(one is Circle)
    print(two is Circle)
    Look(one)
    Look(two)
}
```

```output
true
false
2.0
hello
not a circle
```

## Operators

**Status: Implemented.**

A struct (or class) gets an operator by having a method with a fixed name. There is no other way to define one, and
`&&`, `||`, `=` and calls cannot be overloaded.

| Operator | Method | Shape |
|---|---|---|
| `a + b` | `Plus` | `T Plus(this, U other)` |
| `a - b` | `Minus` | `T Minus(this, U other)` |
| `a * b` | `Times` | `T Times(this, U other)` |
| `a / b` | `Divide` | `T Divide(this, U other)` |
| `a % b` | `Remainder` | `T Remainder(this, U other)` |
| `-a` | `Negate` | `T Negate(this)` |
| `a == b`, `a != b` | `Equals` | `bool Equals(this, T other)` (OS2065 for another result) |
| `a < b`, `<=`, `>`, `>=` | `Compare` | a signed whole number: below 0, 0 or above 0 (OS2065 otherwise) |
| `x[i]` (read) | `Get` | `ref T Get(this, I i)` |
| `x[i] = v`, `x[i] += v` | `At` | `ref T At(ref this, I i)` |

`a += b` means `a = a + b` (the same for the other compound operators). The other operand may be of another type
(`V2 Times(this, f32 s)` gives `v * 2.0`). An operator a struct does not have is OS2012, which lists the names.
`List` and `Map` have `Get` and `At`, so `list[i]` and `map[key] = v` work.

```okayscript run
module main

struct V2 {
    f32 x
    f32 y
    V2 Plus(this, V2 o) { return V2 { x = x + o.x, y = y + o.y } }
    V2 Minus(this, V2 o) { return V2 { x = x - o.x, y = y - o.y } }
    V2 Times(this, f32 s) { return V2 { x = x * s, y = y * s } }
    V2 Negate(this) { return V2 { x = -x, y = -y } }
    bool Equals(this, V2 o) { return x == o.x && y == o.y }
}

struct Money {
    i64 cents
    i32 Compare(this, Money o) {
        if (cents < o.cents) return -1
        if (cents > o.cents) return 1
        return 0
    }
}

struct Triple {
    i32[3] v
    ref i32 Get(this, u64 i) { return v[i] }
    ref i32 At(ref this, u64 i) { return v[i] }
}

void main() {
    V2 a = V2 { x = 1.0, y = 2.0 }
    V2 b = V2 { x = 0.5, y = 4.0 }
    V2 c = a + b * 2.0 - -a
    print(c.x)
    print(c.y)
    print(a == a)
    print(a != b)
    c += a
    print(c.x)
    print(Money { cents = 150 } < Money { cents = 275 })
    Triple t = Triple { v = [1, 2, 3] }
    t[1] = 20
    t[2] += 5
    print(t[0] + t[1] + t[2])
}
```

```output
3.0
12.0
true
true
4.0
true
29
```

On a struct that needs cleanup and on classes, operators are method calls like any other: operands are lent, and the
result is a new value.

## Classes

**Status: Implemented** (design note section 38).

A `class` is declared like a struct, with the word `class`. Its values are references to one shared object on the heap,
counted: the object ends when its last reference ends. Copying a class variable copies the reference, so every copy
sees the same fields. Memory rules (counts, `weak` fields, the leak report) are on
[Memory Management](Memory-Management#classes-shared-objects-with-reference-counts).

What is the same as a struct: fields, field starting values, methods, `Init`, `Cleanup`, operators, interfaces,
generics (`class Box2<T>`), `is`/`as`.

What is different:

| | struct | class |
|---|---|---|
| assignment | copies (or moves, if it needs cleanup) | copies the reference: the same object |
| `==` without `Equals` | refused (OS2012) | compares which object |
| `this` in methods | `this`, `ref this` or `own this` | always a reference; `this` and `ref this` mean the same; `own this` is refused (OS2096) |
| changing a field through a read parameter | refused (OS2006) | allowed: the object is shared |
| can be missing | no | `C?` |
| empty value | zeros | none: a class reference is never empty (OS2054 for a field that has no value) |
| module variable | allowed if it needs no cleanup | only as `C?` (OS2060), and not in a program with threads |
| crosses the C boundary | if made of numbers and pointers | never (OS2041) |
| goes to another thread | if Transferable | only a `shareable class` |

`C(args)` makes an object and runs `Init`; `C { field = value }` makes one without `Init` (a field left out takes its
starting value; a `weak` field left out starts empty).

```okayscript run
module main

interface Describes {
    str Kind(this)
}

class Account : Describes {
    str owner
    i64 cents

    void Init(ref this, str who) {
        owner = who
    }
    void Deposit(ref this, i64 amount) {
        cents += amount
    }
    str Kind(this) { return "account" }
}

void PayInterest(Account a) {
    a.cents += a.cents / 10        // allowed: the object is shared
}

void main() {
    Account mine = Account("Ann")
    Account same = mine
    same.Deposit(1000)
    PayInterest(mine)
    print(mine.cents)
    print(mine == same)
    Account other = Account { owner = "Bob", cents = 5 }
    print(other == mine)
    Describes d = other
    print(d.Kind())
}
```

```output
1100
true
false
account
```

## Shareable classes

**Status: Implemented** (design note section 38).

`shareable class` is a class whose reference count is changed with atomic CPU instructions, so its objects may be used
by several threads at once. In exchange, every field must be safe to read from several threads (OS2097: numbers,
`Atomic`, `Mutex`, `Channel`, `Shared`, other shareable classes, immutable data) and fields are set only in `Init` and
by starting values (OS2098); what changes goes through an `Atomic` or a `Mutex` field. See
[Multithreading and Async](Multithreading-and-Async#shareable-classes) for an example.

## Visibility across modules: public

**Status: Implemented** for top-level names; **not checked** for fields and methods.

A program can be split into several module files; `import geo` reads `geo.okay` from the same folder (see
[Getting Started](Getting-Started)). Another module's names are written with the module's name in front
(`geo.Vec2`). Only names marked `public` can be used from another module (OS2030 otherwise): structs, classes, enums,
interfaces, functions, constants and module variables.

```okayscript file=geo.okay
module geo

public struct Vec2 {
    f64 x
    f64 y
    f64 Length2(this) { return x * x + y * y }
}

public Vec2 Make(f64 x, f64 y) {
    return Vec2 { x = x, y = y }
}

f64 Helper() {
    return 1.0
}
```

```okayscript run
module main
import geo

void main() {
    geo.Vec2 v = geo.Make(3.0, 4.0)
    print(v.Length2())
    print(v.x)
}
```

```output
25.0
3.0
```

Fields and methods of a public struct can be used from any module whether or not they are marked `public` (the
compiler accepts the word on them, but does not check it today). The prelude's public names (`print`, `List`, `Map`,
`String`, `Box`, `Optional`, `LiveBlocks` and the rest of `std.core`, `std.mem`, `std.collections` and `std.text`)
are usable everywhere without an import or a module name.

## Not done yet

- `??` and `?.` on optional values (stage 4 of the design note, section 11); use `match`.
- Interface default bodies, `extend`, generic interfaces, interface inheritance, a generic struct implementing an
  interface (OS2011; design note 29.3).
- `const` generic parameters.
- Partial moves (moving one field out of a struct) are refused.
- Access control on fields and methods (`public` is accepted there but not checked).
- `@c_layout` and other attributes (design note 21.7); structs already use the C layout.

## Sources

- Design: `docs/scripting/okayscript_systems_design.md` sections 1.4 (grammar), 2 (types, generics, interfaces),
  22 (methods, enums, match, generics), 23.4 (operator names), 29 (interfaces, operators, starting values), 38 (classes).
- Compiler: `okayscript/native/src/ModuleParser.cpp` (syntax), `okayscript/native/src/Check.cpp` (rules and every
  error code).
- Standard library: `okayscript/std/core.okay` (`Optional<T>`).
- Tests: `okayscript/native/tests/run/` `structs_basic`, `field_starting_values`, `methods_basic`, `enum_match`,
  `enum_layout`, `generics_basic`, `interfaces`, `operators`, `operators_class`, `class_*`; `tests/bad/` for the
  refusals.
