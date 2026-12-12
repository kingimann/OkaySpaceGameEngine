# Structures and Objects

OkayScript has two ways to group data. A **struct** is a value: it lives where it is declared (on the stack, inside
another value, in an array), and assigning it copies it (or moves it, if it owns heap memory). A **class** is a shared
object on the heap that is reached through counted references. Both can have methods, a `constructor` that makes a
value, a `destructor` that runs when it ends, operators and interfaces. **Enums** name a fixed set of cases, which
may carry data, and `match` takes them apart. **Generics** write a type or function once for many types; **interfaces**
describe what a type can do and allow calls through a value whose exact type is known only while the program runs.

Everything on this page is about module files (compiled by `okayscript build`) and is **Implemented** on linux-x64,
linux-arm64 and windows-x64 unless a section says otherwise.

## Contents

- [Structs](#structs)
- [Field starting values](#field-starting-values)
- [Methods](#methods)
- [Constructor: making a value](#constructor-making-a-value)
- [Destructor](#destructor)
- [Layout and size](#layout-and-size)
- [Enums](#enums)
- [Enums with data](#enums-with-data)
- [match](#match)
- [Optional values](#optional-values)
- [Generics](#generics)
- [Interfaces](#interfaces)
- [Constraints: generics with interfaces](#constraints-generics-with-interfaces)
- [extend: adding methods and interfaces to a type](#extend-adding-methods-and-interfaces-to-a-type)
- [is and as](#is-and-as)
- [Operators](#operators)
- [Made from the fields: Equality, Hashing, Ordered, Copying, Text](#made-from-the-fields-equality-hashing-ordered-copying-text)
- [Saving and loading: JSON and binary from the fields](#saving-and-loading-json-and-binary-from-the-fields)
- [Fieldwise maths](#fieldwise-maths)
- [Classes](#classes)
- [Shareable classes](#shareable-classes)
- [Visibility: public, internal, private](#visibility-public-internal-private)
- [Properties: get and set](#properties-get-and-set)
- [Events: event, emit, subscribe and unsubscribe](#events-event-emit-subscribe-and-unsubscribe)
- [Not done yet](#not-done-yet)
- [Sources](#sources)

## Structs

**Status: Implemented.**

A struct declaration lists its fields, one per line (or separated by `;` on one line). A field is written type first,
as variables are. A **struct literal** `Name { field = value, ... }` makes a value; every field must be given unless it
has a [starting value](#field-starting-values) (OS2010 otherwise). Fields are read and changed with `.`.

```okayscript run
struct Vec2 {
    public double x
    public double y
}

struct Rect { public Vec2 min; public Vec2 max }

function Area(Rect r) -> double {
    return (r.max.x - r.min.x) * (r.max.y - r.min.y)
}

Vec2 a = Vec2 { x = 1.0, y = 2.0 }
var b = Vec2 { x = 4.0, y = 6.0 }      // `var`: the type comes from the value
Rect r = Rect { min = a, max = b }
print(Area(r))
Rect c = r                               // a copy
c.max.x = 10.0
print(r.max.x)
print(c.max.x)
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
    public double x
    double y
}

function main() {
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
- A struct field can be an array (`int[4]`), another struct, an enum, a `string_view`, a slice (`T[]`, round E6: the
  view rule keeps the struct from outliving what the slice looks into), a raw pointer, a function value, a `string`, a
  `List`, a `Box`, an interface value or a class reference. A class's field cannot be a slice (OS2161).
- A struct that holds a value that needs cleanup (a `string`, a `List`...) needs cleanup itself, so it **moves**
  instead of being copied (see [Memory Management](Memory-Management#moves)).
- Structs are compared with `==` only if they have an `Equals` method ([Operators](#operators)).

## Field starting values

**Status: Implemented.**

A field may have a starting value: `int hp = 100`. It is used by `T()`, by `T(args)` (before the constructor runs), by a struct
literal that leaves the field out, and by arrays and module variables that start without a value. The value is worked
out where it is needed, in the struct's own module, so it may name that module's constants.

```okayscript run
const BASE = 40

struct Stats {
    public int hp = BASE + 60
    public float speed = 2.5
    bool alive = true
    public string_view name = "nobody"
    public long kills
}

Stats a = Stats()
print(a.hp)
print(a.name)
print(a.kills)
Stats b = Stats { hp = 5, name = "bob", kills = 3 }
print(b.hp)
print(b.speed)
Stats[3] many
print(many[2].hp)
```

```output
100
nobody
0
5
2.5
100
```

In `T()`, arrays and module variables, a field without a starting value starts as zeros (0, `false`, an empty `string_view`,
a null pointer), when its type allows zeros. A struct literal must still name it.

## Methods

**Status: Implemented.**

A method is a function written inside a struct. Its first parameter is `this`, the value the method is called on, in
one of three modes (the same as other parameters, see [Memory Management](Memory-Management#parameter-modes-read-ref-and-own)):

| Written | Meaning |
|---|---|
| `function Name(this, ...) -> T` or `function Name(...) -> T` | reads the value; changing a field is refused (OS2006) |
| `function Name(ref this, ...) -> T` | may change the value's fields |
| `function Name(own this, ...) -> T` | takes the value (it moves into the method) |

Inside a method, fields and other methods are named on their own (`hp`, `Heal(5)`); `this` names the whole value.
A method is called with `value.Name(args)`. Calls work on variables, fields, array elements, `ref` results and new
values (`MakeList().Length()`). A `ref this` method called on a variable changes that variable; the call site does not
write `ref`.

```okayscript run
struct Counter {
    public int hits
    public int misses

    public function Hit(ref this) { hits++ }
    public function Miss(ref this, int n) {
        misses += n
    }
    public function Total() -> int { return hits + misses }
    public function Reset(own this) -> Counter {
        return Counter { hits = 0, misses = 0 }
    }
}

struct Pair {
    public Counter left
    public Counter right
}

var p = Pair { left = Counter { hits = 0, misses = 0 }, right = Counter { hits = 5, misses = 1 } }
p.left.Hit()
p.left.Hit()
p.right.Miss(3)
print(p.left.Total())
print(p.right.Total())
Counter c = p.right.Reset()
print(c.Total())
```

```output
2
9
0
```

```okayscript error=OS2006
module main

struct Counter {
    int hits
    function Hit(this) { hits++ }
}

function main() {
    Counter c = Counter { hits = 0 }
    c.Hit()
}
```

```text
main.okay:5:26: error OS2006: this method borrows `this` to read: write `ref this` to change it
        function Hit(this) { hits++ }
                             ^
```

`this` exists only in methods (a parameter named `this` elsewhere is OS2055; the word used in a plain function is an unknown name, OS2001). There is no function overloading: two methods (or two functions) of one name
are refused (OS2004); give them different names, or use [default argument values](Functions-and-Control-Flow).

## Constructor: making a value

**Status: Implemented** (since 2026-12-05; before, a method named `Init` did this job).

- `T()` on a struct without a constructor makes a value from zeros and the field starting values. It is refused when
  the type cannot start as zeros (OS2054), for example a struct holding an interface value, a function value or a
  class reference without `?`. A struct with a constructor can start as zeros only when it says so with `@zeroable`
  (round E4; `string` does: its zero is the empty text, so a struct with `string` fields can be made with `T()`).
- `constructor(parameters) { ... }`, written in the struct or class, makes `T(args)` possible: the value starts from
  zeros and the starting values, then the constructor runs with the arguments. It has no `function` word, no result
  type and no `this` parameter: it always changes the value being made, as a method with `ref this` would (OS2101,
  OS2046, OS2055 otherwise). A type has one constructor (OS2004 for a second one); default values give it optional
  parameters. Once a struct has a constructor, every `T(...)` calls it, so `T()` needs a constructor without
  parameters (OS2005 otherwise: "`Account.constructor` takes 2 arguments, got 0"). `T(args)` on a struct without a
  constructor is OS2005.
- A struct literal (`T { ... }`) does not run the constructor; it must set every field that has no starting value
  (OS2010), even one that could be zero.
- A constructor cannot throw an error (OS2095): write a function that makes the value and throws. It is not called by
  hand (`p.constructor(..)` is OS2045).
- A field whose type needs cleanup and cannot start as zeros (an `fs.File`, another struct with a constructor, a class
  reference, a function value) holds no value until the constructor sets it. The constructor must set it on every
  path, and must not read it or call a method of `this` before then (OS2250). Its first `=` cleans up nothing (the
  zero bytes are not a value: an `fs.File` of zeros would be standard input); a later `=` cleans up the value it
  replaces.
- The old form, a method `void Init(ref this, ...)`, is OS2101 with what to write instead.
- For built-in types, `int()` is 0, `bool()` is `false`, and so on.

```okayscript run
struct Account {
    public string_view owner
    public long cents = 0
    public int version = 1

    public constructor(string_view who, long start) {
        owner = who
        cents = start
    }
    public function Deposit(ref this, long amount) {
        cents += amount
    }
}

Account a = Account("Ann", 500)
a.Deposit(250)
print(a.owner)
print(a.cents)
print(a.version)
print(int())
```

```output
Ann
750
1
0
```

### Made from the fields, and `with`

**Status: Implemented** in the native compiler (all three targets), expressiveness round E1 (2026-12-05). In the
script VM since 2026-12-10 (design note 125): `P(..)` from the fields (in order, then by name), with or without `new`,
for a class with no constructor and no base, checked while running; and since 2026-12-10 (design note 127) struct
literals `P { x = 1 }` (no constructor run) and `v with { y = 0 }`, checked while running. Since 2026-12-10 (design
note 129) a struct is a value in `okayscript script` too: assigning, passing, returning or storing one copies it (its
struct fields too) and a class stays shared, as natively; the engine's game scripts still share every object. `with`
on a class is refused there with the native OS2107 message, while running (design note 132). Since design note 134 a
parameter, a `foreach` name and a method without `ref this` cannot change a struct in `okayscript script` either
(OS2006, the native message; a field written alone, an assigned name or a `ref this` call on itself is refused before
the code runs, a place reached through the name while running).

- A struct or class **without** a constructor is made from its fields in the order they are written: `Vec3(1.0, 2.0,
  3.0)` is `Vec3 { x = 1.0, y = 2.0, z = 3.0 }` (the same code). Fields with a starting value may be left off the end;
  more values than fields, or too few for the fields without a starting value, is OS2005. A generic struct takes its
  type arguments from the values (`Pair(7, "seven")` is a `Pair<int, string_view>`). `T()` keeps its meaning.
- `v with { y = 0.0 }` is a copy of the struct value `v` with those fields changed. A value that needs cleanup moves
  into the copy (so `v` cannot be used after it until it is set again, OS2059); the old value of each changed field is
  cleaned up. `with` on a class (its values refer to one shared object) or on a `weak` field is OS2107.

```okayscript run
module main

struct Vec3 {
    public float x
    public float y
    public float z = 1.0
}

function main() {
    Vec3 a = Vec3(1.0, 2.0)
    Vec3 b = a with { y = 5.0 }
    print(a.y)
    print(b.y)
    print(b.z)
}
```

```output
2.0
5.0
1.0
```

The same in a script, through the script VM (`okayscript script`), with a struct literal:

```okayscript vm
struct Vec3 {
    public float x
    public float y
    public float z = 1.0
}

var a = Vec3 { x = 1.0, y = 2.0 }
var b = a with { y = 5.0 }
print(a.y)
print(b.y)
print(b.z)
```

```output
2.0
5.0
1.0
```

```okayscript error=OS2005
module main

struct P {
    int x
}

function main() {
    P p = P(5, 6)
}
```

```text
main.okay:8:11: error OS2005: `P(..)` is made from its fields in order (x): it takes at most 1 argument, got 2
        P p = P(5, 6)
              ^
```

## Destructor

**Status: Implemented** (since 2026-12-05; before, a method named `Cleanup` did this job).

`destructor() { ... }`, written in the struct or class, runs by itself when the value ends: at the end of its
variable's block, when its variable is given a new value, or when the object's last reference ends (for a class). It
takes no parameters and has no result (OS2046) and no `this` parameter (it works on the value that ends). It is never
called by hand (OS2045). After it, the fields are cleaned up in the order they are declared. The old form, a method
`void Cleanup(ref this)`, is OS2101. The full rules are on
[Memory Management](Memory-Management#cleanup-when-a-value-ends).

## Layout and size

**Status: Implemented.**

A struct's fields are laid out in the order they are written, each at an offset that is a multiple of its alignment
(for a number, its size; for a struct or array, the largest alignment inside it), and the size is rounded up to the
largest alignment, as C does on the same machine. `SizeOf<T>()` is the
size in bytes, a constant known while compiling; `NeedsCleanup<T>()` says whether the type needs cleanup.

```okayscript run
struct Mixed {
    public unsigned char a
    public long b
    public bool c
    public short d
    public unsigned int e
}

var m = Mixed { a = 255, b = -1, c = true, d = -300, e = 4000000000 }
unsafe {
    unsigned long base = &m as unsigned long
    print((&m.b as unsigned long) - base)
    print((&m.c as unsigned long) - base)
    print((&m.d as unsigned long) - base)
    print((&m.e as unsigned long) - base)
}
print(SizeOf<Mixed>())
print(NeedsCleanup<Mixed>())
print(NeedsCleanup<string>())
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
[Native Library Interoperability](Native-Library-Interoperability) relies on. An array field (`int[3]`) is laid out
inline. One array type may hold at most 1 MiB. `@packed` (no padding) and `@align(n)` change a struct's layout
([Attributes](Language-Reference#attributes), round E3); `@c_layout` checks that a struct has C's layout and only
fields C has (design note 122).

## Enums

**Status: Implemented.**

A plain enum names a set of whole-number cases. Cases count up from 0, or from a value given with `=`. The number type
under it is chosen by the compiler, or written after a colon (`enum Small : unsigned char`). A value that does not fit the type is
OS2003.

- A case is written `Color.Red`; inside `match` and `case` the enum name may be left out.
- `==` and `!=` compare plain enums. `as` turns one into a whole number (`Color.Blue as int`); the other way is refused
  (OS2016): name a case.
- `switch` works on plain enums (see [Functions and Control Flow](Functions-and-Control-Flow)).
- A plain enum can start as zeros only if one case is 0 (OS2054 otherwise).
- Round E3: `e.Name()` is the case's name (a `string_view`), `print(e)` writes it; `E.Count` is the number of cases (a
  constant), `E.Cases()` an array of every case in order, `E.FromValue(n)` the case whose number is n as an `E?` (None
  when no case has it: never a cast). `Cases` and `FromValue` are for plain enums (OS2134 otherwise). A plain enum
  compares (`Compare`) and hashes as its number.
- Round E3: `T[E]` is an array with one element per case of E, indexed by E's values (`stats[Stat.Mana]`); E's cases
  must be numbered 0, 1, 2 ... in order (OS2134), an index that is a number is OS2135, and an array literal for it gives
  every case. The index is still checked while running (a value made with `as` from a number could be out of range).
- The script VM (since 2026-12-10, design note 142): in `okayscript script` a case prints its name (`print(c)`,
  `$"{c}"`, a List of cases) and has `c.Name()`; `==`, `!=`, `as int`, `switch` and `match` work on it as natively.
  Since design note 154 `E.Count`, `E.Cases()`, `E.FromValue(n)`, `E.Case.Name()` and `T[E]` arrays are there too (a
  `T[E]` or `T[N]` declared without a value starts as zeros, and a literal must give every item, OS2002, on both
  sides); the VM does not refuse a number as a `T[E]` index, and its arrays are shared where natively they are copied.
  In the engine's game scripts a case is its number.

```okayscript run
enum Color { Red, Green = 5, Blue }

enum Small : unsigned char { A, B, C = 200 }

function Name(Color c) -> string_view {
    switch (c) {
        case Color.Red: return "red"
        case Color.Green: return "green"
        default: return "other"
    }
}

Color c = Color.Blue
print(Name(c))
print(c as int)
print(Small.C as unsigned char)
print(c == Color.Blue)
print(SizeOf<Small>())
```

```output
other
6
200
true
1
```

```okayscript run
enum Stat { Health, Mana, Speed }
enum Code : unsigned char { Ok = 0, Moved = 30, Missing = 44 }

float[Stat] base = [100.0, 50.0, 1.5]
print(base[Stat.Mana])
print(Stat.Count)
foreach (s in Stat.Cases()) {
    print(s.Name())
}
print(Code.FromValue(30))
print(Code.FromValue(31))
print(Code.Missing)
```

```output
50.0
3
Health
Mana
Speed
Has(Moved)
None
Missing
```

## Enums with data

**Status: Implemented.**

A case may carry values: `Circle(double r)`. Such an enum is laid out as the tag (which case it is) followed by room for
the largest case. Values are made with `Shape.Circle(2.0)`; a case with data must be given its values (OS2005). Since round E3,
`==`, `!=`, `Hash()`, `Compare` (case order, then the values), `Copy()`, `Name()` and `print` work on them case by
case (okay.core's EnumEquals and the others, made with okay.meta for each enum; a value whose type has not got the
method is OS2132). An enum that holds a value that needs cleanup needs cleanup itself. A recursive enum goes through `Box<T>` (see [Memory Management](Memory-Management#box)).

Generic enums work the same way: `enum Maybe<T> { Some(T value), Nothing }`.

The script VM has them too since 2026-12-10 (design note 154): `Shape.Circle(2)` (each value converted to the case's
declared type, OS2002 otherwise), `match` with `Rect(w, h)`, guards, `_` and literals inside and the same coverage
rules (OS2050, OS2052), `==` by case and values, `print` and `Name()`, and generic enums (`Maybe<long>.Some(4)`). Not
in the VM: `Hash()`, `Compare` and `Copy()` on them.

```okayscript vm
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

var s = Shape.Rect(2, 3)
print(s)
print(Area(s))
print(Area(Shape.Circle(2)))
print(s == Shape.Rect(2, 3))
```

```output
Rect(2, 3)
6
12
true
```

## match

**Status: Implemented.**

`match (value) { pattern => result ... }` picks the first arm whose pattern fits. It works on enums (plain, with data,
generic), whole numbers, chars, bools and `string_view`s. An arm's right side is one statement or a `{ }` block.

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

- **Every value has an arm** (OS2050, which names the missing cases). A match on numbers or `string_view`s needs `_`.
- **Every arm can be reached** (OS2051).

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

Shape[4] all = [Shape.Circle(2), Shape.Rect(3, 3), Shape.Rect(2, 5), Shape.Dot]
long sum = 0
foreach (s in all) {
    sum += Area(s)
}
print(sum)
match (sum) {
    31 => print("thirty-one")
    _ => print("something else")
}
string_view word = "beta"
match (word) {
    "alpha" => print(1)
    "beta" => {
        print(2)
        print("found beta")
    }
    _ => print(3)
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
    Circle(long r),
    Rect(long w, long h),
    Dot
}

function Area(Shape s) -> long {
    match (s) {
        Circle(r) => return r
        Dot => return 0
    }
}

function main() {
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

**Status: Implemented** (`T?`, `match`, and since round E1 `??`, `?.`, `x is Has(v)`, `None` alone and a `T` used
as a `T?`; native compiler only).

`T?` is a value that may be missing. It is the standard library's enum `Optional<T>` with two cases, `None` and
`Has(T value)`. Make one with `Optional<T>.Has(v)` or `Optional<T>.None`; read it with `match`. Class references that
may be missing, `weak` fields and `as` all use it.

```okayscript run
function Find(int[] xs, int want) -> int? {
    for (unsigned long i = 0; i < xs.length; i++) {
        if (xs[i] == want) {
            return Optional<int>.Has(i as int)
        }
    }
    return Optional<int>.None
}

function Show(int? r) {
    match (r) {
        Has(i) => print(i)
        None => print("missing")
    }
}

int[4] xs = [5, 6, 7, 8]
Show(Find(xs, 7))
Show(Find(xs, 9))
```

```output
2
missing
```

The shorter forms (expressiveness round E1): `return i as int` and `return None` in `Find`, `Find(xs, 7) ?? -1`, `a?.b`
and `if (r is Has(i))`; they are described with an example on
[Data Types and Variables](Data-Types-and-Variables#shorter-optionals).

## Generics

**Status: Implemented.**

A function, struct or enum can take type parameters in `< >`. The compiler makes one copy per distinct list of type
arguments ("monomorphization"), so a generic costs nothing at run time. Type arguments are worked out from the
arguments, from the type the value goes to, and from the constructor's parameters; write them when they cannot be
(`Zero<int>()`, OS2053 otherwise). A wrong number of type arguments is OS2056.

Each copy is checked on its own: `Max<T>` that uses `>` works for numbers and chars, and `Max<bool>` is refused at the
call that makes it (OS2012, naming the copy). To check a generic once, against a set of methods, give it a
[constraint](#constraints-generics-with-interfaces).

```okayscript run
function Max<T>(T a, T b) -> T {
    if (a > b) {
        return a
    }
    return b
}

struct Pair<A, B> {
    public A first
    public B second

    public function Swapped() -> Pair<B, A> {
        return Pair<B, A> { first = second, second = first }
    }
}

enum Maybe<T> { Some(T value), Nothing }

function Or<T>(Maybe<T> m, T other) -> T {
    match (m) {
        Some(v) => return v
        Nothing => return other
    }
}

function Sum<T>(T[] xs) -> T {
    T total = T()
    foreach (x in xs) {
        total += x
    }
    return total
}

print(Max(3, 7))
print(Max<long>(10, -2))
print(Max('a', 'z'))
var p = Pair<int, string_view> { first = 1, second = "one" }
var q = p.Swapped()
print(q.first)
print(Or(Maybe.Some(42), 0))
print(Or(Maybe<long>.Nothing, 9))
double[2] b = [0.5, 0.25]
print(Sum(b))
print(SizeOf<Pair<int, string_view>>())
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

A method can have type parameters of its own (round E6): `function Map2<U>(this, (T) => U f) -> Pair<U>`, worked out
from the arguments at each call (a lambda's result too) or written (`p.Map2<string_view>(..)`); not in an interface
(OS2160). A type parameter can stand for a function, `F: (T) => R` ([Language Reference](Language-Reference#function-type-parameters-and-lambda-copies)).
Not in the language: `const` generic parameters (`T[N]` for any N) and a generic function used as a value (each OS2011;
for the last, wrap a call in a lambda). Generic interfaces are described under
[Interfaces](#generic-interfaces-and-generic-structs-that-implement-one).

## Interfaces

**Status: Implemented** (linux-x64, linux-arm64, windows-x64). Default method bodies, an interface that extends
another, generic interfaces, generic structs that implement an interface and [`extend`](#extend-adding-methods-and-interfaces-to-a-type)
were added on 2026-12-03 (design note section 47).

An interface lists methods, usually without bodies (a body is a [default](#default-method-bodies)). A struct (or class) says which interfaces it implements after a colon, and
must have each method with the same `this` mode, parameters and result (OS2063).

The script VM (`okayscript script`) has them too since 2026-12-10 (design note 156): interfaces with methods and
default bodies, an interface that extends others, `struct S : I, J`, interface values in variables, parameters and
lists, constraints `T: Shape` and `T: Shape + Named`, `x is S`, `if (x is S name)` and `x as S`. A missing method is
OS2063 while the file is read, and a value that does not implement the interface OS2062 where it is declared or passed,
as natively. Not checked there: what a default body may use (natively only the interface's own methods), a generic
interface's type arguments, an interface value returned or put in a list.

```okayscript vm
interface Shape {
    function Area(this) -> double
    function Name(this) -> string_view {
        return "shape"
    }
}

struct Square : Shape {
    public double side
    public function Area(this) -> double { return side * side }
}

function Show(Shape s) {
    print($"{s.Name()} {s.Area()}")
}

Shape one = Square { side = 3.0 }
Show(one)
print(one is Square)
```

```output
shape 9.0
true
```

A variable whose type is an interface holds **any** struct that implements it, and its method calls go through a table
of functions chosen while the program runs ("dynamic dispatch"). The interface value **owns** its struct in a heap
block of its own (so the struct's destructor runs when the interface value ends). Given to a read parameter, a struct is
only looked at, with no heap block.

```okayscript run
interface Shape {
    function Area(this) -> double
    function Grow(ref this, double by)
}

interface Named {
    function Name(this) -> string_view
}

struct Circle : Shape, Named {
    public double r
    public function Area(this) -> double { return 3.0 * r * r }
    public function Grow(ref this, double by) { r = r + by }
    public function Name(this) -> string_view { return "circle" }
}

struct Square : Shape {
    public double side
    public function Area(this) -> double { return side * side }
    public function Grow(ref this, double by) { side = side + by }
}

function Total(List<Shape> shapes) -> double {
    double t = 0.0
    for (unsigned long i = 0; i < shapes.Length(); i++) {
        t = t + shapes[i].Area()
    }
    return t
}

function Make(bool round) -> Shape {
    if (round) {
        return Circle { r = 1.0 }
    }
    return Square { side = 3.0 }
}

List<Shape> shapes = List<Shape>()
shapes.Push(Circle { r = 1.0 })
shapes.Push(Square { side = 2.0 })
shapes.Push(Make(false))
print(Total(shapes))
shapes.At(0).Grow(1.0)
print(Total(shapes))
```

```output
16.0
25.0
```

Rules and limits:

- Interface methods take `this` or `ref this`, never `own this` (OS2063), and cannot return a `ref` place (OS2063).
- An interface method may throw (`function Area(this) -> double throws E`); the struct's method that implements it must say the same
  `throws E`, or neither throws (OS2095). See [typed errors](Functions-and-Control-Flow#typed-errors-throws-try-catch).
- An interface value has no zero, so a struct holding one cannot be made with `T()` (OS2054).
- A struct that does not say `: Shape` (or get it through [`extend`](#extend-adding-methods-and-interfaces-to-a-type))
  cannot be used as a Shape (OS2062), even if it has the methods.

### Default method bodies

An interface method may have a body. A struct or class that implements the interface and does not write that method
gets the default; one that writes it keeps its own.

- The default sees **only the interface's own methods** (and those of the interfaces it extends), called on their own
  (`Area()`) or after `this.`. A field of the struct, or a method only the struct has, is refused (OS2063: "a default
  body of I sees only I's methods"). So a default means the same for every struct that takes it.
- The default is compiled as a method of each struct that takes it, so calls are direct when the struct is known and
  it fills the struct's slot for dynamic dispatch. It can also be called on the struct itself (`d.Name()`).
- Names inside a default resolve in the module of the interface that declares it.
- A struct that has a field with the method's name cannot take the default (OS2063).

```okayscript run
interface Shape {
    function Area(this) -> double
    function Name(this) -> string_view {
        return "shape"                   // a default body
    }
    function Double(this) -> double {
        return Area() * 2.0              // a default may call the interface's other methods
    }
}

struct Square : Shape {
    public double side
    public function Area(this) -> double {
        return side * side
    }
    public function Name(this) -> string_view {
        return "square"                  // writes its own: the default is not used
    }
}

struct Dot : Shape {
    public function Area(this) -> double {
        return 0.0
    }                                    // takes both defaults
}

function Describe(Shape s) {
    print(s.Name())
    print(s.Double())
}

Describe(Square { side = 2.0 })
Describe(Dot {})
Dot d = Dot {}
print(d.Name())                      // also callable on the struct directly
```

```output
square
8.0
shape
0.0
shape
```

A default that reads a field of the struct:

```okayscript error=OS2063
module defaultfield

interface Named {
    function Name(this) -> string_view {
        return this.label
    }
}

struct Tag : Named {
    public string_view label
}

function main() {
    Tag t = Tag { label = "x" }
    print(t.Name())
}
```

```text
defaultfield.okay:5:21: error OS2063: a default body of Named sees only Named's methods, not `label` of the struct
            return this.label
                        ^
```

Fix: add a method to the interface (`function Label(this) -> string_view`) and call it from the default.

### Interfaces that extend another

`interface Solid : Shape { ... }` gives Solid all of Shape's methods, then its own. A Solid value **is** a Shape value
(`Shape s = solid` needs no conversion, and `is`/`as` still work through it). A struct that implements Solid implements
Shape too, and a type parameter `T: Solid` has Shape's methods. Chains are fine (`Labeled : Solid : Shape`).

- Several bases (round E6): `interface C : A, B` gives C A's methods, then B's (a method both share is one); a struct
  that implements C implements A and B, and `T: C` has all their methods. A C value is passed on as its first base only
  (`A a = c`; `B b = c` is OS2160: make the B from the struct).
- Refused: an interface that extends itself through a chain (OS2004), a base's method listed again (OS2004), and a
  Shape value where a Solid is wanted (OS2002).

```okayscript run
interface Shape {
    function Area(this) -> double
}

interface Solid : Shape {
    function Volume(this) -> double
    function Density(this) -> double {
        return Volume() / Area()         // a default may use the base interface's methods
    }
}

struct Cube : Solid {
    public double s
    public function Area(this) -> double {
        return 6.0 * s * s
    }
    public function Volume(this) -> double {
        return s * s * s
    }
}

function AreaOf(Shape x) -> double {
    return x.Area()
}

function Heavy<T: Solid>(T x) -> double {
    return x.Density() + x.Area()        // a constraint by Solid has Shape's methods too
}

Cube c = Cube { s = 3.0 }
Solid so = c
print(so.Volume())
Shape sh = so                        // a Solid value is a Shape value
print(sh.Area())
print(AreaOf(c))                     // Cube implements Shape through Solid
print(Heavy<Cube>(c))
```

```output
27.0
54.0
54.0
54.5
```

### Generic interfaces and generic structs that implement one

- **Generic interfaces**: `interface Source<T>`, `interface Keyed<K, V>`, `interface Sink<T> : Source<T>`. Each list
  of type arguments is an interface of its own (`Source<long>` and `Source<string_view>` are different interfaces). A struct
  implements one instance (`struct Range : Source<long>`); a constraint can name one (`S: Source<long>`, or
  `M: Keyed<K, V>` using the generic's other type parameters). The name without its type arguments is OS2056.
- **A constraint on the interface's own type parameter** (2026-12-10, design note 122): `interface Ranked<T: Ordered>`
  is an interface only for types T that meet the constraint, so its default bodies may use what the constraint gives
  (compare two T values here). Naming `Ranked<Point>` where Point is not Ordered is OS2062 at the constraint, with
  where it was used; a generic that names `Ranked<T>` needs the same constraint on its own T
  (`function Top<T: Ordered, R: Ranked<T>>(R r)`).
- **A generic struct that implements an interface**: `struct Stack<T> : Sized`. Each instance (`Stack<long>`,
  `Stack<string_view>`) implements it, and a default body works for instances too. An instance that lacks a method the
  interface needs is refused where it is first used (OS2063, naming the instance).

```okayscript run
interface Source<T> {
    function Next(ref this, ref T out) -> bool
}

interface Sized {
    function Count(this) -> unsigned long
    function Empty(this) -> bool {
        return Count() == 0
    }
}

struct Range : Source<long> {
    public long at
    public long end
    public function Next(ref this, ref long out) -> bool {
        if (at >= end) {
            return false
        }
        out = at
        at += 1
        return true
    }
}

// A generic struct that implements an interface: each instance (Stack<long>, Stack<str>) implements it.
struct Stack<T> : Sized {
    List<T> items
    public function Push(ref this, T v) {
        items.Push(v)
    }
    public function Count(this) -> unsigned long {
        return items.Length()
    }
}

function SumAll<S: Source<long>>(ref S src) -> long {
    long total = 0
    long v = 0
    while (src.Next(ref v)) {
        total += v
    }
    return total
}

Range r = Range { at = 1, end = 5 }
print(SumAll<Range>(ref r))
List<Sized> all = List<Sized>()
Stack<long> a = Stack<long>()
a.Push(4)
a.Push(5)
all.Push(a)
all.Push(Stack<string_view>())
for (unsigned long i = 0; i < all.Length(); i++) {
    print(all.Get(i).Count())
    print(all.Get(i).Empty())
}
```

```output
10
2
false
0
true
```

```okayscript run
interface Ranked<T: Ordered> {
    function Count(this) -> unsigned long
    function At(this, unsigned long i) -> T
    function Best(this) -> T {
        T best = At(0)
        for i in 1..Count() {
            if (At(i) > best) {
                best = At(i)
            }
        }
        return best
    }
}

struct Scores : Ranked<long> {
    public long[3] values
    public function Count(this) -> unsigned long {
        return 3
    }
    public function At(this, unsigned long i) -> long {
        return values[i]
    }
}

Scores s = Scores { values = [4, 11, 7] }
print(s.Best())
```

```output
11
```

## Constraints: generics with interfaces

**Status: Implemented.**

`T: Shape` (or `T: Shape + Named`) on a type parameter means "any type that implements these interfaces". The generic
is checked once, with `T` having only the interfaces' methods (OS2010 for any other), and each copy is compiled with
direct calls (no table): "static dispatch". A type argument that does not implement the interfaces is OS2062.
Constraints work on generic functions and generic structs.

```okayscript run
interface Shape {
    function Area(this) -> double
}

interface Named {
    function Name(this) -> string_view
}

struct Circle : Shape, Named {
    public double r
    public function Area(this) -> double { return 3.0 * r * r }
    public function Name(this) -> string_view { return "circle" }
}

struct Square : Shape {
    public double side
    public function Area(this) -> double { return side * side }
}

function AreaOf<T: Shape>(T s) -> double {
    return s.Area()
}

function Describe<T: Shape + Named>(T s) -> string_view {
    return s.Name()
}

struct Pair<T: Shape> {
    public T a
    public T b
    public function Sum(this) -> double { return a.Area() + b.Area() }
}

print(AreaOf(Circle { r = 2.0 }))
print(AreaOf(Square { side = 1.5 }))
print(Describe(Circle { r = 1.0 }))
Pair<Square> p = Pair<Square> { a = Square { side = 1.0 }, b = Square { side = 2.0 } }
print(p.Sum())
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
    function Area(this) -> double
}

struct Rock {
    public double weight
}

function AreaOf<T: Shape>(T s) -> double {
    return s.Area()
}

function main() {
    print(AreaOf(Rock { weight = 1.0 }))
}
```

```text
main.okay:11:20: error OS2062: Rock does not implement Shape, which AreaOf needs of `T` (used at main.okay:16:11)
    function AreaOf<T: Shape>(T s) -> double {
                       ^
```

## extend: adding methods and interfaces to a type

**Status: Implemented** (linux-x64, linux-arm64, windows-x64; since 2026-12-03, design note section 47). In
`okayscript script` since 2026-12-12 (design note 213) for a struct or class of the same file: its methods join the
type's own (one written twice is OS2004 at the second) and its interfaces join the type's list; `extend` of a generic
type, of a type of another module or of the language's (`List<T>`) is refused there with its place (native only).

```text
extend Type : Iface1, Iface2 { methods }
extend Type { methods }
extend module.Type : Iface { methods }
```

`extend` adds methods, and optionally interfaces, to a struct or class declared elsewhere, even in another module. This
is how a library's type gets an interface the library never knew about.

- The added methods are checked in the module that writes the `extend`, and are methods of the type everywhere
  (`public` makes them usable from other modules, as usual). An `extend` adds no fields.
- An `extend` without `: I` only adds methods. Several `extend` blocks may extend the same type.
- With `: I`, the type must then have every method of I, its own, added in an `extend`, or a [default](#default-method-bodies)
  (OS2063 otherwise).
- A generic type is extended for every instance (round E6): `extend List<T> { function Second(this) -> T { .. } }`
  gives every `List` the method, the Lists made before the `extend` and after it (each method checked where a call
  uses it). `extend List<long>` is OS2160 (an extend names type parameters).
- Refused: a type that is not a struct or class (OS2062), a method the type already has (OS2004), and a constructor or
  a destructor (OS2046: they belong in the type's own declaration).

```okayscript file=geometry.okay
module geometry

// A library's type, written without knowing the interface the program gives it.
public struct Rect {
    public double w
    public double h
    public function Area(this) -> double {
        return w * h
    }
}
```

```okayscript run
module main
import geometry

interface Shape {
    function Area(this) -> double
    function Name(this) -> string_view {
        return "shape"
    }
}

// Give the library's Rect this program's interface, and a new method.
extend geometry.Rect : Shape {
    public function Name(this) -> string_view {
        return "rect"
    }
    public function Perimeter(this) -> double {
        return 2.0 * (w + h)
    }
}

// An `extend` without an interface only adds methods; several may extend one type.
extend geometry.Rect {
    public function IsSquare(this) -> bool {
        return w == h
    }
}

function Show(Shape s) {
    print(s.Name())
    print(s.Area())
}

function main() {
    geometry.Rect r = geometry.Rect { w = 2.0, h = 3.0 }
    print(r.Perimeter())
    print(r.IsSquare())
    Show(r)
}
```

```output
10.0
false
rect
6.0
```

A constructor and a destructor cannot be added:

```okayscript error=OS2046
module extendbad

struct P {
    long x
}

extend P {
    destructor() {
    }
}

function main() {}
```

```text
extendbad.okay:8:5: error OS2046: the destructor belongs in the declaration of P, not in `extend`
        destructor() {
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
interface Shape {
    function Area(this) -> double
}

struct Circle : Shape {
    public double r
    public function Area(this) -> double { return 3.0 * r * r }
}

struct Label : Shape {
    public string text
    public function Area(this) -> double { return 0.0 }
}

function Look(Shape s) {
    if (s is Label l) {
        print(l.text.AsStr())
    }
    Circle? c = s as Circle
    match (c) {
        Has(v) => print(v.r)
        None => print("not a circle")
    }
}

Shape one = Circle { r = 2.0 }
Shape two = Label { text = string("hello") }
print(one is Circle)
print(two is Circle)
Look(one)
Look(two)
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
| `a + b` | `Plus` | `function Plus(this, U other) -> T` |
| `a - b` | `Minus` | `function Minus(this, U other) -> T` |
| `a * b` | `Times` | `function Times(this, U other) -> T` |
| `a / b` | `Divide` | `function Divide(this, U other) -> T` |
| `a % b` | `Remainder` | `function Remainder(this, U other) -> T` |
| `-a` | `Negate` | `function Negate(this) -> T` |
| `a == b`, `a != b` | `Equals` | `function Equals(this, T other) -> bool` (OS2065 for another result) |
| `a < b`, `<=`, `>`, `>=` | `Compare` | a signed whole number: below 0, 0 or above 0 (OS2065 otherwise) |
| `x[i]` (read) | `Get` | `function Get(this, I i) -> ref T` |
| `x[i] = v`, `x[i] += v` | `At` | `function At(ref this, I i) -> ref T` |

`a += b` means `a = a + b` (the same for the other compound operators). The other operand may be of another type
(`function Times(this, float s) -> V2` gives `v * 2.0`). An operator a struct does not have is OS2012, which lists the names.
`List` and `Map` have `Get` and `At`, so `list[i]` and `map[key] = v` work.

In the script VM (`okayscript script`) the same methods are the operators since 2026-12-10 (design note 191), except
`Get` and `At` (not yet; a script's `x[i]` on an object reads a map entry), and the OS2065 shape checks: a missing
method is OS2012 when the line runs. Before, `a + b` on two structs gave a wrong answer without a word.

```okayscript run
struct V2 {
    public float x
    public float y
    public function Plus(this, V2 o) -> V2 { return V2 { x = x + o.x, y = y + o.y } }
    public function Minus(this, V2 o) -> V2 { return V2 { x = x - o.x, y = y - o.y } }
    public function Times(this, float s) -> V2 { return V2 { x = x * s, y = y * s } }
    public function Negate(this) -> V2 { return V2 { x = -x, y = -y } }
    public function Equals(this, V2 o) -> bool { return x == o.x && y == o.y }
}

struct Money {
    public long cents
    public function Compare(this, Money o) -> int {
        if (cents < o.cents) return -1
        if (cents > o.cents) return 1
        return 0
    }
}

struct Triple {
    public int[3] v
    public function Get(this, unsigned long i) -> ref int { return v[i] }
    function At(ref this, unsigned long i) -> ref int { return v[i] }
}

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

## Made from the fields: Equality, Hashing, Ordered, Copying, Text

**Status: Implemented** (round E3, 2026-12-05; design note section 67) on linux-x64, linux-arm64 and windows-x64; not
in the script VM.

A struct or class asks the compiler for the usual methods by listing okay.core's interfaces after its name (owner
default 2 of the expressiveness plan: no new keyword). Each method is made field by field, in declaration order, while
compiling (each interface's default body walks the fields with [okay.meta](Standard-Library-Reference#okaymeta)), so it
is the method a person would write by hand for those fields, with the same machine code. A method the type writes
itself takes the place of the one made.

| Interface (okay.core, in the prelude) | Method made | What it does | Gives |
|---|---|---|---|
| `Equality` | `Equals(this, Self other) -> bool` | every field `==` (as `&&` would join them; a float NaN is not equal to itself) | `==`, `!=`, `Map` keys |
| `Hashing` | `Hash(this) -> unsigned long` | each field's `Hash()`, mixed in order (`h * 31 + next`, wrapping) | `Map` keys |
| `Ordered` | `Compare(this, Self other) -> int` | the first field that differs decides (round E2's constraint, now with a default body) | `<` `<=` `>` `>=`, `Sort`, `math.Min` |
| `Copying` | `Copy(this) -> Self` | a value of its own: each field that owns something copied with its own `Copy` | deep copies |
| `Text` | `AppendText(this, ref string out)` | `Name { field = value, ... }` | `print(x)`, text of Lists |

Every value type has these methods too, so a field of any of them can take part: the numbers, `bool`, `char` and
`string_view` (`x.Hash()`, `x.Compare(y)`, `x.Copy()` and `x.AppendText(ref s)` are built in; floats hash 0.0 and -0.0
alike), `string`, arrays and `List` (item by item), `Map` (`==`, `Copy`, text), `T?` and every enum (the case, then
its values: see [Enums](#enums)), a class reference (`==` is the same object unless the class has `Equals`). A struct
with no cleanup copies as itself. A field whose type has not got the method (a struct that does not list the
interface) is OS2132, shown at that field.

```okayscript run
struct AssetKey : Equality, Hashing, Ordered, Copying, Text {
    public string package
    public string path
    public int version
}

Map<AssetKey, long> sizes = Map<AssetKey, long>()
sizes.Set(AssetKey(string("core"), string("tex/a.png"), 2), 10)
sizes.Set(AssetKey(string("core"), string("tex/a.png"), 1), 20)
print(sizes.Get(AssetKey(string("core"), string("tex/a.png"), 1)))
List<AssetKey> keys = List<AssetKey>()
keys.Push(AssetKey(string("zeta"), string("b"), 1))
keys.Push(AssetKey(string("core"), string("tex/a.png"), 2))
keys.Sort()
print(keys[0])
AssetKey k = keys[1].Copy()
print(k == keys[1])
```

```output
20
AssetKey { package = core, path = tex/a.png, version = 2 }
true
```

The same program with each method written by hand (Init, Equals, Hash, Compare, Copy and a text function) was 86
lines; this one is 17. Measured (design note 67): the made methods compile to the same instructions as hand-written
ones of the same fields (Equals, Hash, Compare, Copy and AppendText of three structs: the same IR on all three targets
for 15 of 16, the 16th one instruction shorter; on x86-64 11 byte for byte the same, 4 differing only in the size of the
stack frame, where the made code keeps one more local).

```okayscript error=OS2132
struct Plain {
    public int x
}
struct Key : Equality {
    public int id
    public Plain p
}
print(Key { id = 1, p = Plain { x = 2 } } == Key { id = 1, p = Plain { x = 2 } })
```

In `okayscript script` (since 2026-12-12, design note 224) a struct that lists these gets the same methods with the
same answers: `==`, `<` and `Sort()` use them, a `Map` takes such a struct as a key, `print` and `$"{v}"` write
`Name { field = value, .. }` (or the struct's own `AppendText`), and a field that cannot take part is OS2132 before the
script runs. A struct that does not list `Text` and has no `AppendText` cannot be printed in a script either. A field
whose type is a struct of the file starts as that struct's zero value, as natively.

## Saving and loading: JSON and binary from the fields

**Status: Implemented** (round E4, 2026-12-05; design note section 68) on linux-x64, linux-arm64 and windows-x64; not
in the script VM.

A struct that lists `json.Fields` ([okay.json](Standard-Library-Reference#okayjson)) is written as a JSON object of its
fields and read back from one; `binary.Fields` ([okay.binary](Standard-Library-Reference#okaybinary)) does the same in
our own compact binary form. The two methods are made field by field while compiling (default bodies written with
okay.meta, as Equality's are), so writing appends the text key by key and reading sets each field straight from the
text, with no tree in between. A field of a type that has no form (a function value, a class, a pointer) stops the
compile at that field (OS2140).

- `json.Write(value)` gives the text; `json.Read<T>(text)` gives a T or throws `json.ReadError` with the line, the column
  and the place in the document (`window.height`). A key the text leaves out keeps the field's starting value; a value
  of the wrong kind or out of range is a mistake; a key no field has is passed over, unless the struct says
  `@json(strict)`.
- Field attributes: `@json("key")` (another key in the text), `@json(skip)`, `@json(required)`; `@json(names)` on an enum
  writes its cases' names instead of their numbers. `@binary(skip)` for the binary form.
- `T()` is where reading starts, so every field needs a starting value or a type that can start as zeros: numbers,
  `bool`, `string` (round E4: `@zeroable`, its zero is the empty text), `List`, `Map`, `T?`, a plain enum with a case 0,
  `dynamic`.

```okayscript run
import okay.json

struct Point : json.Fields, Equality {
    public double x
    public double y
}
struct Path : json.Fields, Equality {
    public string name
    public List<Point> points
    @json(required) public long id
}

Path p = Path()
p.name = string("route")
p.id = 7
p.points.Push(Point { x = 1.5, y = -2.0 })
string text = json.Write(p)
print(text)
Path back = json.Read<Path>(text.AsStr()) catch Path()
print(back == p)
Path none = json.Read<Path>("{\"name\": \"no id\"}") catch Path()
print(none.id)
```

```output
{"name":"route","points":[{"x":1.5,"y":-2.0}],"id":7}
true
0
```

## Fieldwise maths

**Status: Implemented** (round E3) on all three targets; not in the script VM.

`struct V : math.Fieldwise<T>` (every field of the one number type `T`, else OS2133) gets `+` and `-` (Plus, Minus),
`*` and `/` by a `T` (Times, Divide), unary `-` (Negate), `Scale(other)` (field times field), `Min(other)`,
`Max(other)`, `Abs()`, `Clamp(low, high)` (okay.math's functions per field), `AllAtLeast(other)`, `AllAtMost(other)`,
and `v[i]` (Get, At; the index is checked, a panic past the last field). Each is made field by field while compiling.
The zero value is `V()`; a value with every field `s` is `V(s, s, s)`. A method the struct writes takes the place of the
made one (vec3.okay keeps its own approximate `Equals`, and its C++ rules for Min and Max).

```okayscript run
import okay.math

struct V3 : math.Fieldwise<float>, Text {
    public float x
    public float y
    public float z
}

V3 a = V3(1.0, -2.0, 3.0)
V3 b = V3(0.5, 4.0, -1.0)
print(a + b * 2.0)
print(-a)
print(a.Max(b))
print(a[1])
a[2] = 7.0
print(a.Clamp(V3(), V3(1.0, 1.0, 1.0)))
```

```output
V3 { x = 2.0, y = 6.0, z = 1.0 }
V3 { x = -1.0, y = 2.0, z = -3.0 }
V3 { x = 1.0, y = 4.0, z = 3.0 }
-2.0
V3 { x = 1.0, y = 0.0, z = 1.0 }
```

## Classes

**Status: Implemented** (design note section 38).

A `class` is declared like a struct, with the word `class`. Its values are references to one shared object on the heap,
counted: the object ends when its last reference ends. Copying a class variable copies the reference, so every copy
sees the same fields. Memory rules (counts, `weak` fields, the leak report) are on
[Memory Management](Memory-Management#classes-shared-objects-with-reference-counts).

What is the same as a struct: fields, field starting values, methods, the constructor and the destructor, operators, interfaces,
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

`C(args)` makes an object and runs its constructor; `C { field = value }` makes one without it (a field left out takes its
starting value; a `weak` field left out starts empty).

The script VM (`okayscript script`) copies a struct and shares a class the same way since 2026-12-10 (design note
129): assigning, passing, returning or storing a struct copies it, its struct fields too. A game script in the engine
still shares every object.

```okayscript run
struct Spot {
    public long x
}
class Marker {
    public Spot at
}
var a = Spot { x = 1 }
var b = a
b.x = 2
Marker m = Marker { at = a }
Marker n = m
n.at.x = 3
print(a.x)
print(b.x)
print(m.at.x)
```

```output
1
2
3
```

```okayscript vm
struct Spot {
    public long x
}
class Marker {
    public Spot at
}
var a = Spot { x = 1 }
var b = a
b.x = 2
Marker m = Marker { at = a }
Marker n = m
n.at.x = 3
print(a.x)
print(b.x)
print(m.at.x)
```

```output
1
2
3
```

```okayscript run
interface Describes {
    function Kind(this) -> string_view
}

class Account : Describes {
    public string owner  // its own copy: a class object cannot keep a view of its caller's text (the view rule)
    public long cents

    public constructor(string_view who) {
        owner = string(who)
    }
    public function Deposit(ref this, long amount) {
        cents += amount
    }
    public function Kind(this) -> string_view { return "account" }
}

function PayInterest(Account a) {
    a.cents += a.cents / 10        // allowed: the object is shared
}

Account mine = Account("Ann")
Account same = mine
same.Deposit(1000)
PayInterest(mine)
print(mine.cents)
print(mine == same)
Account other = Account { owner = string("Bob"), cents = 5 }
print(other == mine)
Describes d = other
print(d.Kind())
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
`Atomic`, `Mutex`, `Channel`, `Shared`, other shareable classes, immutable data) and fields are set only in the constructor and
by starting values (OS2098); what changes goes through an `Atomic` or a `Mutex` field. See
[Multithreading and Async](Multithreading-and-Async#shareable-classes) for an example.

## Visibility: public, internal, private

**Status: Implemented** (owner point 3, design note 75): checked while compiling, for top-level names and for every
member (field, method, constructor, property and accessor), on every target, and by the script VM while it runs.

| Word | On a member (field, method, constructor, property, accessor) | On a top-level name |
|---|---|---|
| none | **private**: only the type's own code may use it | this module only |
| `private` | the same as none (the word may be written to say it) | the same as none |
| `internal` | any code of the same module | the same as none |
| `public` | any code | other modules too (`import`) |
| `protected` | refused (OS2191): OkayScript types do not inherit, so it has nothing to mean | refused (OS2191) |

"The type's own code" is its methods, its constructor and destructor, its property accessors, the lambdas written in
them, and the methods of an `extend` of the type written in the same module. It may use a private member of any value
of its type, not only of `this` (a `Richer(Account other)` method reads `other.cents`). The library's modules
(`okay.*`) are one module for `internal` (they are built together: okay.dynamic reads a List's items). Using a member
that is not visible is OS2190, which names the member, its type and where it is declared:

```okayscript error=OS2190
struct Account {
    long cents = 5
}
var a = Account()
print(a.cents)
```

The same rule covers the ways of making and copying a value. `P(args)` runs a constructor, which is private unless it
says `public` (or `internal`), so a type decides who may make it. A struct literal `P { x = 1 }`, `p with { x = 2 }`
and `P(a, b)` made from the fields (no constructor) set fields, so each field they set must be visible: a type with
private fields is made by its constructor. A destructor has no visibility (it runs wherever the value ends, OS2192 if a
word is written), and a method that implements an interface's method must be `public` (anyone holding the interface may
call it, OS2192); an interface's own methods are public and take no word.

```okayscript file=bank.okay
module bank

public struct Account {
    public string owner
    long cents            // private: Account's own code
    internal long audits  // this module
    public constructor(string_view who, long start) {
        owner = string(who)
        cents = start
    }
    public function Deposit(ref this, long amount) {
        cents += amount
        audits++
    }
    public function Richer(this, Account other) -> bool {
        return cents > other.cents  // another Account's private field: Account's own code
    }
    public long Balance { get => cents }  // a property (below): read anywhere, set by nobody outside
}

public function Audits(Account a) -> long {
    return a.audits  // internal: any code of module bank
}
```

```okayscript run
import bank

var a = bank.Account("ann", 100)
var b = bank.Account("bob", 50)
a.Deposit(25)
print(a.owner)
print(a.Balance)
print(a.Richer(b))
print(bank.Audits(a))
```

```output
ann
125
true
1
```

okay.meta sees only the fields visible where it is asked: `when foreach (f in meta.Fields<T>())`, `meta.Count<T>()` and
`meta.All<T>(..)` written outside T leave out the fields that code may not use (as if they were not there), and
`meta.Make<T>(..)`, which sets every field, is OS2190 when one is hidden. The interfaces whose default bodies a type
takes by listing them (`Equality`, `Hashing`, `Ordered`, `Copying`, `Text`, `json.Fields`, `binary.Fields`, math's
`Fieldwise`) are the type's own code, so they work on every field, private ones included: a type that lists
`json.Fields` is saved and loaded whole, as it asked.

The editor's completion offers only the members the code at the cursor may use. Programs written before this rule
(when members were public in practice) are moved to it by the migration tool:
`python3 scripts/okayscript_migrate_types.py --visibility FILES` asks the compiler (`okayscript check --visibility-list`)
which declarations a use needs made visible and writes `public` (or, in the library, `internal`) before them.

The prelude's public names (`print`, `List`, `Map`, `string`, `Box`, `Optional`, `LiveBlocks` and the rest of
`okay.core`, `okay.mem`, `okay.collections` and `okay.text`) are usable everywhere without an import or a module name.
Their own helpers are not: `Map.Find` (the slot of a key) and a List's memory are private to okay.collections.

## Properties: get and set

**Status: Implemented** (owner point 9, design note 75) in structs and classes, generic ones included, on every target;
the script VM has the same form.

A property is a member read and set like a field that runs code: `T Name { get { .. } set { .. } }`. `get` gives the
value (`get => expression` for a short one); `set` takes the new value as `value`. A property with only `get` is read
only (setting it is OS2198), one with only `set` can only be set. Inside the type's methods it is written alone, as a
field is (`Hp -= 4` is `this.Hp -= 4`). `x.P += v` and `x.P++` read it with `get` and set it with `set`. An accessor may
be less visible than its property (`public long Hp { get .. private set .. }`: read anywhere, set only by the type's own
code), never more (OS2192).

```okayscript run
struct Rect {
    public double w
    public double h
    public double Area { get => w * h }
    public double Width {
        get { return w }
        set {
            if (value < 0.0) {
                w = 0.0
            } else {
                w = value
            }
        }
    }
}

class Player {
    long hp = 10
    public long Hp { get { return hp } private set { hp = value } }
    public function Hit(ref this, long damage) {
        Hp -= damage
        if (Hp < 0) {
            Hp = 0
        }
    }
}

var r = Rect(2.0, 3.0)
print(r.Area)
r.Width = -1.0
print(r.Width)
r.Width += 2.5
print(r.Area)
var p = Player()
p.Hit(4)
print(p.Hp)
```

```output
6.0
0.0
7.5
6
```

Each read is a call of the `get` accessor and each write a call of `set`: methods named `get_Area` and `set_Area` (the
names the script VM gives them too; they show in stack traces and may be called by those names, and a type cannot have
a property and a method of one of those names). That is the same code as a method call, so a small accessor costs
nothing once the optimizer takes it into its caller (test `same_code/properties`). A property is not a field: it has no place, so it cannot be lent with `ref`
(OS2198), okay.meta does not list it, and a struct literal does not set it. In `x.P += v` the code before `.P` runs
twice (once for `get`, once for `set`), so it may not call anything (OS2198: put it in a variable first). The forms
`{ get; set; }` without bodies (write a field) and `set => ..` (write `set { .. }`) are OS2199, and so is a property
named like a field or method of its type. Interfaces have no properties yet.

## Events: event, emit, subscribe and unsubscribe

**Status: Implemented** (design note 73) in compiled code and in the script VM.

- `event Died(string_view who, int lastHit)` in a struct or a class, or as a local variable, declares an **event**: a
  list of handlers, empty to start with. It is a value of okay.core's `Event<(string_view, int) => void>`.
- `x.Died += handler` subscribes a function or an `own` lambda; `x.Died -= handler` removes the most recently
  subscribed handler that is the same function value. `x.Died.Subscribe(f)` gives a number that `x.Died.Cancel(n)`
  removes; `Count()` and `Clear()` too.
- `emit x.Died(args)` calls every handler with the arguments, **in the order they were subscribed**. Each argument is
  worked out once, before the first handler runs.
- **Changing an event while it is emitted is safe.** A handler subscribed during an emit is not called by that emit; a
  handler removed during it is not called if it has not run yet. A handler may remove itself, subscribe others, or
  emit the same event again (the removed ones are cleaned up when the outermost emit ends).
- An event's parameters are read only (no `ref` or `own`: OS2222) and it gives no result (OS2223). A handler is kept by
  the event, so a lambda that borrows local names cannot be one (OS2064: write `own (..) => ..`).

```okayscript run
struct Player {
    public string name
    public int hp
    public event Died(string_view who, int lastHit)

    public function Hit(ref this, int damage) {
        hp -= damage
        if (hp <= 0) {
            emit Died(name, damage)
        }
    }
}

function Announce(string_view who, int lastHit) {
    print($"{who} died (last hit {lastHit})")
}

Player p = Player { name = string("Ada"), hp = 10 }
p.Died += Announce
p.Died += own (who, hit) => print("a second handler")
p.Hit(4)
p.Hit(7)
p.Died -= Announce
p.Hit(1)
print(p.Died.Count())
```

```output
Ada died (last hit 7)
a second handler
a second handler
1
```

A handler that removes another, and one subscribed during an emit:

```okayscript run
class Bus {
    public event Changed(int v)
}

function Second(int v) {
    print($"second {v}")
}

Bus bus = Bus()
Bus same = bus
bus.Changed += own (v) => {
    print($"first {v}")
    same.Changed -= Second
    same.Changed += own (n) => print($"added {n}")
}
bus.Changed += Second
emit bus.Changed(1)
emit bus.Changed(2)
bus.Changed.Clear()
```

```output
first 1
first 2
added 2
```

What the compiler refuses:

```okayscript error=OS2221
event Moved(int x, int y)
emit Moved(1)
```

| Code | Refused |
|---|---|
| OS2220 | `emit` of something that is not an event, or without its arguments in parentheses |
| OS2221 | the wrong number of arguments to `emit` |
| OS2222 | `ref`, `own` or `borrow` on an event's parameter or on an emit's argument |
| OS2223 | a result on an event |
| OS2224 | an event reached other than through a name or fields of one (`emit Make().Died(1)`) |

In the script VM, `event Died` (no parameter list: script values have no fixed types) declares an event in a script or
a class; `+=`, `-=` and `emit Died(args)` work the same way, with the same order and removal rule, and calling the
event (`Died(args)`) raises it as `emit` does. Since 2026-12-12 (design note 232) `okayscript script` also takes the
native form: `event Died(string_view who, int lastHit)` at the top level and in a struct or class, `own (..) => ..`
handlers that keep copies of the values they use, `Count()`, `Clear()`, `Subscribe(f)` with its number, `Cancel(n)` and
`Unsubscribe(f)`, and OS2221, OS2222 and OS2223 as natively. Since design note 237 it also refuses, while reading, a
function of another type as a handler (OS2002), a lambda that borrows a variable as one (OS2064), an event named through
a call or an item (OS2224), and a top-level event used in a function (OS2112). Since design note 241 it also checks a
typed lambda against the event (each written parameter type, OS2002 at the parameter; the number of parameters, OS2002
at the lambda) and a local that holds a lambda when it is subscribed: one that borrows names is OS2064, one of another
type OS2002, as natively.

```okayscript vm
class Enemy {
    public event Died
}
var e = new Enemy()
function Report(who) {
    print("report " + who)
}
e.Died += who => print("died: " + who)
e.Died += Report
emit e.Died("orc")
e.Died -= Report
emit e.Died("elf")
```

```output
died: orc
report orc
died: elf
```

## Not done yet

- An interface method with type parameters of its own (OS2160); `extend` of one instance of a generic type (OS2160).
  (A constraint on an interface's own type parameter and `const` generic parameters came on 2026-12-10, design note
  122.)
- Partial moves (moving one field out of a struct) are refused.
- Properties in an interface; `{ get; set; }` without bodies (OS2199).
- `@section` (design note 1.4). `@packed`, `@align(n)` and declared attributes are in (round E3), `@c_layout` since
  2026-12-10 (design note 122).
- A static method (a `Vec3.Zero()` without a value): write `Vec3()` for the zero value. The plan's `Fieldwise.Zero()`
  and `All(s)` wait for it.

## Sources

- Design: `docs/scripting/okayscript_systems_design.md` sections 1.4 (grammar), 2 (types, generics, interfaces),
  22 (methods, enums, match, generics), 23.4 (operator names), 29 (interfaces, operators, starting values), 38 (classes), 47 (default bodies, `extend`, interface bases, generic
  interfaces), 72 (events), 75 (visibility, named arguments, properties).
- Compiler: `okayscript/native/src/ModuleParser.cpp` (syntax), `okayscript/native/src/Check.cpp` (rules and every
  error code).
- Standard library: `okayscript/okay/core.okay` (`Optional<T>`; `Event<F>`; Equality, Hashing, Ordered, Copying, Text and the enum
  and array helpers, round E3), `okayscript/okay/math.okay` (Fieldwise), `okayscript/okay/meta.okay`.
- Tests: `okayscript/native/tests/run/` `structs_basic`, `field_starting_values`, `methods_basic`, `enum_match`,
  `enum_layout`, `generics_basic`, `interfaces`, `interface_default`, `interface_extends`, `generic_interface`,
  `generic_implements`, `extend_local`, `extend_modules/`, `operators`, `operators_class`, `class_*`; round E3:
  `derive_basic`, `derive_map_key`, `derive_cleanup`, `fieldwise`, `enum_reflect`, `enum_array`, `print_text`,
  `attributes`, `meta_fields`, `meta_cases`; design note 73: `events_basic`, `events_order`; `tests/bad/` for the
  refusals.
