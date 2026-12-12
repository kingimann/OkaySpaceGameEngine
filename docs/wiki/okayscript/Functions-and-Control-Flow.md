# Functions and Control Flow

This page covers how to write and call functions in OkayScript module files: parameters and how they receive their
arguments (read, `ref`, `own`), default values, named arguments, results and `ref` results, generic functions, function values and
lambdas. It then covers every control-flow statement (`if`, `while`, `for`, `do`-`while`, `repeat`, `foreach`, `break`,
`continue`, `switch`, `match`), compile-time `when` blocks, typed errors (`throws`, `throw`, `try`, `catch`) and panics. Methods (functions inside a struct) are on
[Structures and Objects](Structures-and-Objects).

Contents

- [Functions](#functions)
- [Parameters: read, ref and own](#parameters-read-ref-and-own)
- [Default argument values](#default-argument-values)
- [Named arguments](#named-arguments)
- [Results and return](#results-and-return)
- [ref results](#ref-results)
- [Generic functions](#generic-functions)
- [Function values and lambdas](#function-values-and-lambdas)
- [if and else](#if-and-else)
- [while and for](#while-and-for)
- [do-while](#do-while)
- [repeat](#repeat)
- [foreach](#foreach)
- [break and continue](#break-and-continue)
- [switch](#switch)
- [match](#match)
- [if and match as values](#if-and-match-as-values)
- [when: choices made while compiling](#when-choices-made-while-compiling)
- [Typed errors: throws, try, catch](#typed-errors-throws-try-catch)
- [Panics](#panics)
- [unsafe functions](#unsafe-functions)

## Functions

Status: **Implemented** (linux-x64, linux-arm64, windows-x64).

```text
function Name(T1 a, T2 b) -> R { ... }      returns a value of type R
function Name(T1 a) { ... }                 returns nothing
```

- A function starts with `function`, then its name, then its parameters (each written `type name`), then `->` and
  the result type; with nothing after the parameters it returns nothing (`-> void` is refused, OS2101). Prefixes go
  before `function`: `public function`, `unsafe function`, `export "C" function`. Methods, interface methods,
  `extern "C"` declarations and generic functions are written the same way (`function Max<T>(T a, T b) -> T`).
- The old form with the result type first (`long Add(long a, long b)`, `void Run()`) is refused with OS2101, at its
  first word, with what to write: ``a function is written `function Name(parameters) -> result`: write `function
  Add(...) -> long` ``. `scripts/okayscript_migrate_types.py` rewrites old source (status: **Implemented**, since
  2026-12-05).
- `->` is for a declared result; function **types** and lambdas keep `=>`: `(int) => int`, `(int x) => x + 1`. A
  function that returns a function value: `function Adder(long k) -> (long) => long`.
- Functions can be written in any order and can call themselves (recursion) or each other. Any number of parameters
  is allowed, of any type (structs too).
- There is **no overloading**: two functions with one name in one module is OS2004. Use different names or default
  values.
- Calling with the wrong number of arguments is OS2005; an argument of the wrong type is OS2002.
- Functions cannot be nested inside other functions; a lambda is the way to write a function inside one.
- A program needs no `main` (design note 65): the statements at the top of a program file run in order, and a
  top-level `return n` gives the exit code. An explicit `function main()` stays possible instead of top-level
  statements (both: OS2110). A function cannot use a variable of the top-level code (OS2112): pass it as a parameter.
  See [Language Reference](Language-Reference#program-files).

```okayscript run
function Factorial(long n) -> long {
    if (n <= 1) {
        return 1
    }
    return n * Factorial(n - 1)
}

function IsEven(unsigned int n) -> bool {
    if (n == 0) {
        return true
    }
    return IsOdd(n - 1)
}

function IsOdd(unsigned int n) -> bool {
    if (n == 0) {
        return false
    }
    return IsEven(n - 1)
}

print(Factorial(20))
print(IsEven(10))
```

```output
2432902008176640000
true
```

## Parameters: read, ref and own

Status: **Implemented**. The script VM has `ref` parameters on named functions and methods since 2026-12-10 (design
note 139; the caller's place gets the parameter's last value when the call ends) and the read rule for List and Map
parameters in `okayscript script`; it has no `own`.

How a parameter receives its argument is written on the parameter, and for `ref` again at the call:

| Parameter | At the call | Meaning |
|---|---|---|
| `T x` | `F(a)` | **read**: the function borrows the value to read it; assigning to `x` is OS2006 |
| `ref T x` | `F(ref a)` | **change**: the function borrows the caller's variable (or field, or element) and can change it |
| `own T x` | `F(a)` or `F(own a)` | **take**: the value moves into the function (a number or other plain value is copied); after a move the caller cannot use `a` until it is set again (OS2059) |

- Writing `ref` at the call is required for a `ref` parameter, and refused for others (OS2048).
- A `ref` argument must have exactly the parameter's type (`ref int` does not take a `long`: OS2002).
- One call cannot lend the same value to be changed twice (`Swap(ref a, ref a)` is OS2049). Different elements or
  fields are fine (`Swap(ref c[0], ref c[3])`, `Basis(c.n, ref c.t1, ref c.t2)`), and so are two items of one List
  (`Apply(ref xs[i], ref xs[j])`): the call checks while the program runs that i and j are not the same item, and
  panics if they are.
- Moves only matter for values that need cleanup (`string`, `List`, structs that hold them, ...); see
  [Memory Management](Memory-Management).

```okayscript run
function Bump(ref int n) {
    n += 1
}

function Swap(ref int a, ref int b) {
    int t = a
    a = b
    b = t
}

function Keep(own string s) {
    print(s.AsStr())
}

int x = 5
Bump(ref x)
print(x)
int[4] c = [1, 2, 3, 4]
Swap(ref c[0], ref c[3])
print(c[0])
string s = string("moved away")
Keep(own s)
```

```output
6
4
moved away
```

The same in a script file, run by the script VM:

```okayscript vm
function Bump(ref long n) {
    n += 1
}
function Fill(ref List<long> xs, long count) {
    for i in 0..count {
        xs.Add(i)
    }
}
long x = 5
Bump(ref x)
print(x)
List<long> ys = []
Fill(ref ys, 3)
Bump(ref ys[2])
print(ys)
```

```output
6
[0, 1, 3]
```

Forgetting `ref`:

```okayscript error=OS2048
module noref

function Inc(ref int n) {
    n += 1
}

function main() {
    int x = 1
    Inc(x)
}
```

```text
noref.okay:9:9: error OS2048: `Inc` changes this argument: write `ref` before it
        Inc(x)
            ^
```

## Default argument values

Status: **Implemented**.

`T name = value` gives a parameter a default value. A call may leave out that argument and every one after it.

- Only the last parameters can have defaults (OS2066 otherwise), and never a `ref` parameter (OS2066).
- The default is worked out at each call that leaves it out, in the module of the function (so it may use that
  module's private constants).
- A call may also give arguments by name (next section), and leave out a parameter in the middle that way.

```okayscript run
function Add(int a, int b = 10, int c = 100) -> int {
    return a + b + c
}

print(Add(1))
print(Add(1, 2))
print(Add(1, 2, 3))
```

```output
111
103
6
```

## Named arguments

Status: **Implemented** (owner point 8, design note 75) on every target; the script VM takes the same form.

`name: value` gives the argument of the parameter `name`. Named arguments come after the positional ones, in any order,
and a parameter left out takes its default value, so a call can skip one in the middle. They work for functions,
methods, constructors (`Lamp(power: 100, label: "desk")`), generic functions (the type arguments are worked out from
the named ones as from positional ones), interface methods called through an interface value, and a struct made from
its fields without a constructor (`Size(h: 4, w: 3)`, the names are the fields').

```okayscript run
function Box(long width, long height = 2, long depth = 1) -> long {
    return width * 100 + height * 10 + depth
}

struct Size {
    public long w
    public long h = 1
}

print(Box(1, depth: 5))
print(Box(height: 3, width: 2))
var s = Size(h: 4, w: 3)
print(s.w * 10 + s.h)
```

```output
125
231
34
```

The compiler puts the arguments in the parameters' order and fills in the default values, which is exactly the
positional call (the same code: test `same_code/named_args`). They are worked out in the parameters' order too: when
named arguments are written in another order and two of them call something, the order they would run in differs from
the written one, so that is refused (OS2197: write them in the parameters' order, or put one in a variable first).
Mistakes are found while compiling:

| Mistake | Code |
|---|---|
| a name that is not a parameter (`Box(1, d: 3)`) | OS2193, which lists the parameters |
| a parameter given twice (by position and by name, or by name twice) | OS2194 |
| a positional argument after a named one (`Box(width: 1, 3)`) | OS2195 |
| a parameter without a default value left out (`Box(height: 3)` when width has none) | OS2196 |
| names for a callee that has none: a function value or lambda (its type has no parameter names), `print` and the other built-ins | OS2196 |

```okayscript error=OS2193
function Box(long width, long height = 2) -> long {
    return width * height
}
print(Box(1, depth: 3))
```

## Results and return

Status: **Implemented**.

- `return value` gives the result; `return` alone ends a function with no result (nothing after its parameters). A
  value in a function with no result, or none in a function with a result, is OS2017.
- A function with a result must return on every path: if its end can be reached, it is OS2008. A path that ends in
  `panic(..)`, an endless loop with no `break`, or a `match` whose every arm returns, counts as not reaching the end.
- A result can be any type: a number, a struct (copied out), a `string` or `List` (moved out), an enum, a `T?`.
  A slice can be returned when it looks into what the caller gave (round E6; a slice of the function's own array is
  OS2157, [Arrays and Collections](Arrays-and-Collections#slices-t)).

```okayscript error=OS2008
module noreturn

function Sign(int v) -> int {
    if (v > 0) {
        return 1
    } else if (v < 0) {
        return -1
    }
}

function main() {
    print(Sign(3))
}
```

```text
noreturn.okay:3:10: error OS2008: `Sign` can reach its end without returning a value
    function Sign(int v) -> int {
             ^
```

Fix: end with `return 0`, or make the last branch a plain `else`.

## ref results

Status: **Implemented**.

`function Name(..) -> ref T` returns a **place** inside one of its parameters instead of a copy. The call can be read, assigned
to, passed on as `ref`, or used to call a method, within the statement. The compiler proves that the place really is
inside a `ref` parameter (or a read parameter, then it is read-only), and refuses anything else, such as a local
variable (OS2061).

```okayscript run
struct Grid {
    public int[4] cells
}

function Cell(ref Grid g, unsigned long i) -> ref int {
    return g.cells[i]
}

Grid g = Grid { cells = [0, 0, 0, 0] }
Cell(ref g, 2) = 7
Cell(ref g, 2) += 1
print(g.cells[2])
```

```output
8
```

`List.At(i)` and `Map.At(key)` are `ref` results; that is how `list[i] = v` works.

## Generic functions

Status: **Implemented**.

`function Name<T, U>(..) -> R` declares type parameters. The compiler makes one copy of the function per list of type arguments
it is used with (monomorphization), so a generic call costs the same as a normal one.

- Type arguments are worked out from the arguments (`Biggest(3, 9)` is `Biggest<int>`), then, for what the arguments
  leave open, from the type of the place the result goes (2026-12-10, design note 151): a declared variable, a
  parameter, a field, a `return` (`long x = Make()` is `Make<long>()`). Where an argument tells a type parameter, it
  decides, except a bare literal (`long big = Id(3000000000)` is `Id<long>`). They can also be written out: `Biggest<double>(2.5, 1.0)`. When they cannot be worked out: OS2053.
- A body is checked for each copy; an operation the type does not support is an error at that use
  (`>` on `bool` in `Max<bool>`: OS2012).
- **Constraints** `T: Shape` or `T: Shape + Named` say which interfaces a type argument must implement; then the body
  may call the interfaces' methods on `T`, and a type that does not implement them is OS2062.
- A type parameter can be a function, `F: (T) => R`; a lambda given for it, or for a parameter of a function type, gets
  a copy of the function made for it, in which it is called directly and inlined (round E6, [Language
  Reference](Language-Reference#function-type-parameters-and-lambda-copies)). A lambda's parameter types may be left out
  where the generic says them (`Fold(xs, 0 as long, (acc, x) => acc + x)`).
- `const` type parameters (`<const unsigned long N>`) take a whole number known while compiling instead of a type; see
  [const type parameters](#const-type-parameters) below.
- A generic function with its type arguments written, `Twice<long>`, names one copy of it, and that copy is a function
  value like any other (2026-12-10, design note 151; [below](#function-values-and-lambdas)). Given where a function type
  is wanted (a declared variable, a parameter, a field), the type arguments may be left out: that type's parameters and
  result tell them (`(long) => long f = Twice` is `Twice<long>`; 2026-12-10, design note 156). Where nothing tells them
  (`var f = Twice`, or a type parameter the function type does not name) it is OS2011 (a value is one function), and so
  is a generic with a function-type parameter (`F: (T) => R`), whose copies are made from the lambda a call gives it.
  A method is not a value (generic or not).
- A generic function that calls itself with a type one level bigger each time (`Deep<T>` calling `Deep(W<T> { .. })`)
  would need a copy for every depth, without end. A copy for a type nested more than 32 levels deep is OS2240, which
  names the function and the first copies made (design note 112); before 2026-12-08 the compiler ran until it was
  stopped.

```okayscript run
function Twice<T>(T x) -> T {
    return x + x
}

function Make<T>() -> T {
    return T()
}

function Apply(long[] xs, (long) => long f) -> long {
    long total = 0
    foreach (x in xs) total += f(x)
    return total
}

var f = Twice<double>              // one copy of Twice, as a function value
print(f(1.25))
long[3] xs = [1, 2, 3]
print(Apply(xs[..], Twice))        // Twice<long>: from Apply's parameter type
long zero = Make()                 // T is long: from where the result goes
print(zero)
```

```output
2.5
12
0
```

```okayscript run
function Biggest<T>(T a, T b) -> T {
    if (a > b) {
        return a
    }
    return b
}

interface Named {
    function Name(this) -> string_view
}

struct Cat : Named {
    public function Name(this) -> string_view { return "cat" }
}

function Greet<T: Named>(T who) {
    print(who.Name())
}

print(Biggest(3, 9))
print(Biggest<double>(2.5, 1.0))
print(Biggest('a', 'q'))
Greet(Cat())
```

```output
9
2.5
q
cat
```

**In the script VM** (`okayscript script`, 2026-12-10, design note 153): generic functions, generic structs and
classes, and the built-in constraints (`Ordered`; `math.Number`, `math.Integer`, `math.Floating` with
`import okay.math`) run and are refused the same way, at the same line. The VM keeps one body of each generic; a call
works out the type each type parameter stands for (written, or from the arguments: the first that is not a bare
literal decides, else the first literal), checks the arguments against it and converts them, and gives `T x = v`,
`T()`, `v as T` and a `-> T` result that type. `Box<long> { v = 5 }`, `Box<long>()` and `Cell<double>(2)` give the
fields and constructor parameters written as a type parameter their type, and since 2026-12-12 (design note 213) the
object keeps its type arguments, so its methods' `T x` parameters and `-> T` results take them too (`Box<double>`'s
`Set(2)` keeps 2.0, as natively). Its checks happen when the call runs, not
before (a call that never runs is never checked), and an operation the body does on `T` is checked as the script VM
checks any operation, not per type list. Not in the VM yet: type arguments worked out from where the result goes, a
generic as a function value, `const` type parameters (refused with their line), methods with their own type arguments
written (`b.Echo<long>(x)`), and interfaces as constraints.

```okayscript vm
import okay.math

function Half<T: math.Number>(T x) -> T {
    return x / 2
}

function Sum<T>(T[] xs) -> T {
    T total = T()
    foreach (x in xs) total += x
    return total
}

struct Box<T> {
    public T v
}

print(Half(7))
print(Half(7.0))
long[3] xs = [1, 2, 3]
print(Sum(xs))
var b = Box<double> { v = 3 }
print(b.v)
```

```output
3
3.5
6
3.0
```

### const type parameters

Status: **Implemented** (2026-12-10, design notes 122 and 123). Native compiler
only, every target; not in the script VM.

`const unsigned long N` in a generic's `<..>` takes a **value known while compiling** instead of a type: a literal
(`Fixed<int, 4>`, `Scaled<-2>(7)`), a `const`, a `const` type parameter of the generic around it, or `+ - * / %` on
those (`Fixed<T, N * 2>`, and with a bracket first: `Fixed<T, (N + 1) * 2>`). Its type is any whole-number type
(`signed char` ... `unsigned long`), `bool` (`true`, `false`, a bool constant, `!`, `&&`, `||`) or `char` (`'x'`, a
char constant). In the generic, `N` reads as a constant of that type: in expressions, in array sizes (`T[N]`, whole
numbers only) and in other type arguments. Text is not a `const` parameter (pass it as an ordinary argument).

- **Defaults** (design note 123): `const int H = W` gives the value a use that leaves the argument out gets; it may
  read the parameters before it. Only `const` parameters have defaults, and every parameter after one with a default
  needs one (OS2056). `Grid<int, 3>` and `Grid<int, 3, 3>` are then the same type; a call whose arguments do not tell
  the value takes the default.
- **`when` on one** (design note 123): `when N == 4 { } else when N % 2 == 1 { }` (`== != < > <= >=`, arithmetic on the
  left), `when Strict { }` and `when !Strict { }` for a bool; mixed with `&&`, `||` and build constants. Each copy keeps
  only the block that holds for its value. A bool compares only with `==` and `!=`; a whole number alone is OS2012.

- Each number makes its own copy, as each type does; `Fixed<int, 2 + 2>` and `Fixed<int, 4>` are the same type, and
  `Fixed<int, 3>` is a different one (OS2002 when one is given for the other).
- A call works the number out from an array argument (`long[N] a` given a `long[5]` makes N 5) or from a type
  argument (`Fixed<T, N> f`); otherwise write it (`Count<3>()`, OS2053 when it cannot be told).
- Structs, enums, interfaces and functions may have them; a generic with one is checked in each copy only.
- Mistakes: a number for a type parameter, a type or a variable for a `const` one, a number for a `bool` or `char`
  one, a `float`, `double` or text parameter, too few arguments, or a default on a type parameter (OS2056); a bool or
  char parameter as an array size (OS2020); a number that does not fit its type (OS2003); `N` used as a type (OS2002); `N = 3` (OS2022); a constraint on
  one (OS2056). A struct whose method names a bigger copy of the struct (`function Doubled(this) -> Fixed<T, N * 2>`)
  would make copies without end, since a copy's methods are declared when it is made: OS2240 after 16 (write that
  method as a generic function instead, as below).
- A `>` or `<` inside such a number must be in brackets; a comparison is not a number of this kind anyway.

```okayscript run
struct Fixed<T, const unsigned long N> {
    public T[N] items

    public function Length(this) -> unsigned long {
        return N
    }
}

// T and N worked out from the argument; the result is twice as long
function Doubled<T, const unsigned long N>(Fixed<T, N> f) -> Fixed<T, N * 2> {
    var out = Fixed<T, N * 2>()
    for i in 0..N {
        out.items[i] = f.items[i]
        out.items[i + N] = f.items[i]
    }
    return out
}

function Sum<const unsigned long N>(long[N] a) -> long {
    long s = 0
    for i in 0..N {
        s += a[i]
    }
    return s
}

Fixed<int, 3> a = Fixed<int, 3> { items = [1, 2, 3] }
Fixed<int, 6> b = Doubled(a)
print(b.Length())
print(b.items[4])
long[4] four = [1, 2, 3, 4]
print(Sum(four))
```

```output
6
2
10
```

`bool` and `char` parameters, a default that reads the parameter before it, `when` on a parameter, and an argument
that starts with a bracket:

```okayscript run
const WIDTH = 3

struct Grid<T, const int W, const int H = W> {
    public T[W * H] cells
}

function Count<T, const int W, const int H>(Grid<T, W, H> _g) -> int {
    return W * H
}

function Kind<const int N>() -> string_view {
    when N == 1 {
        return "one"
    } else when N % 2 == 1 {
        return "odd"
    }
    return "even"
}

function Mark<const char C = '-', const bool Twice = false>() {
    print(C)
    when Twice {
        print(C)
    }
}

var g = Grid<int, 3>()
Grid<int, 3, 3> same = g
print(Count(same))
print(Count(Grid<long, (WIDTH + 1) * 2, 2>()))
print(Kind<1>())
print(Kind<7>())
print(Kind<4>())
Mark()
Mark<'*', true>()
```

```output
9
16
one
odd
even
-
*
*
```

## Function values and lambdas

Status: **Implemented**.

- `(T, U) => R` is the type of a function value; `() => void` takes nothing and returns nothing.
- A function named on its own is a value: `Apply(Double, 4)`, also one of another module (`lib.Double`, when it is
  `public`; 2026-12-10). A generic one is a value with its type arguments written (`Twice<long>`, design note 151).
  `unsafe`, C-convention functions and functions with `ref` or `own` parameters cannot be values (OS2011).
- A **lambda** is written `(T a) => expression`, `(a, b) => a < b` (the types come from the function type it goes
  to), or `() => { statements }`. A lambda's parameters are read-only (no `ref` or `own`: OS2048).
- A lambda **borrows** the local names it uses, and can change them. Such a lambda can only be passed to a parameter or
  kept in a local variable (OS2064 when it would outlive the names it borrows, for example when returned or stored in a
  field).
- `own (..) => ..` makes a lambda that keeps **copies** of what it uses (values that need cleanup move in). It can be
  returned, stored and passed anywhere. Its copies can be read, not changed (OS2006).
- A function value cannot be compared or printed. Calling it is `f(args)`.
- **In `okayscript script`** (the script VM, 2026-12-10, design notes 193 and 196): parameters, locals
  (`(long) => long f = ..`, also without a starting value) and fields (`public (long) => long apply`) of a function
  type, and a function named on its own as a value (`f = Twice`, `Apply(Twice, 7)`); a generic one without its type
  arguments is OS2011 there too. A method as a value (`p.Scaled`) is not in the language yet, on either side.

```okayscript run
function Apply((int) => int f, int v) -> int {
    return f(v)
}

function Double(int v) -> int {
    return v * 2
}

function MakeAdder(int k) -> (int) => int {
    return own (int v) => v + k
}

print(Apply(Double, 4))
print(Apply((v) => v * v, 5))
int total = 0
var addTo = (int v) => { total += v }
addTo(4)
addTo(6)
print(total)
var add5 = MakeAdder(5)
print(add5(1))
List<int> list = List<int>()
list.Push(3)
list.Push(1)
list.Push(2)
list.SortBy((a, b) => a > b)
print(list[0])
```

```output
8
25
10
6
3
```

Keeping a borrowing lambda too long:

```okayscript error=OS2064
module escape

function Bad(int k) -> (int) => int {
    return (int v) => v + k
}

function main() {
    print(Bad(1)(2))
}
```

```text
escape.okay:4:12: error OS2064: this lambda borrows `k`: it can only be passed to a parameter or kept in a local variable, not kept longer (write `own (..) => ..` to keep copies)
        return (int v) => v + k
               ^
```

## if and else

Status: **Implemented**.

`if (condition) statement [else statement]`. The condition must be a `bool` (OS2002 for an integer). Braces are
optional for a single statement; `else if` chains work.

```okayscript run
int a = 5
if (a > 3) print("big") else print("small")
if (a > 9) {
    print(1)
} else if (a > 4) {
    print(2)
} else {
    print(3)
}
```

```output
big
2
```

There is no `?:` operator; use `if`/`else` with a variable.

## while and for

Status: **Implemented**. For a loop whose body runs at least once, see [do-while](#do-while).

- `while (condition) statement`.
- `for (init; condition; step) statement`. Each of the three parts may be left out; `for (;;)` loops until `break`.
  `init` may declare a variable (it lives only inside the loop) or be a statement; `step` is an assignment, `++`,
  `--` or a call.
- `for x in xs statement` (since 2026-12-10, design note 191; both sides): the items of a collection, the same loop as
  `foreach (x in xs)`; `x` is read only. A head with `..` is the range loop below.
- `while (true)` and `for (;;)` without `break` never end, and the compiler knows it (code after them is not "missing
  a return").
- `for i in a..b statement` (round E6; in the script VM too since 2026-12-10, design note 125): `i` takes the whole numbers from `a` up to, not including, `b`, which is worked
  out once before the loop; `i` is read only in the body and has the ends' type (int for two literals). It compiles to
  the `for (init; condition; step)` loop with the end in a variable, and never steps past `b`.
  In its head a `{` after `b` starts the body (design note 82), so `b` may be a constant of another module:
  `for i in 0..fx.LINES {` (before 2026-12-06 that was read as a struct literal `fx.LINES { .. }`). A struct literal in
  the head goes in parentheses: `for i in 0..(Span { n = 4 }).n {`; written without them it is OS1002, which says so.

```okayscript run
for (int i = 0; i < 3; i++) {
    print(i)
}
int k = 10
while (k > 1) {
    k = k / 2
}
print(k)
int n = 0
for (;;) {
    n += 3
    if (n > 10) {
        break
    }
}
print(n)
for i in 5..8 {
    print(i * 2)
}
```

```output
0
1
2
1
12
10
12
14
```

## do-while

Status: **Implemented** (linux-x64, linux-arm64, windows-x64; since 2026-12-03, design note section 47).

- `do statement while (condition)`. The body runs once, then the condition is tested; while it is `true`, the body
  runs again. The condition is tested once after every round.
- The body is usually a block (`do { ... } while (c)`). A body without braces ends at the word `while`:
  `do m += 7 while (m < 20)`.
- `continue` jumps to the condition (not to the top of the body); `break` leaves the loop.
- A variable that the body sets is set after the loop, because the body always ran once. A value moved out in the body
  and not set again before the round ends is refused, as in the other loops (OS2059).
- `do` without `while (condition)` after its body is a syntax error (OS1002).

```okayscript run
// Count the digits of a number: 0 has one digit, so the body must run at least once.
function Digits(long v) -> long {
    long n = v
    long count = 0
    do {
        count += 1
        n = n / 10
    } while (n != 0)
    return count
}

print(Digits(0))
print(Digits(12345))

// The body runs once even though the condition is false from the start.
int a = 10
do {
    print(a)
    a += 1
} while (a < 5)

// A body without braces ends at `while`.
int m = 0
do m += 7 while (m < 20)
print(m)

// continue goes to the condition; break leaves the loop.
int j = 0
int odd = 0
do {
    j++
    if (j % 2 == 0) {
        continue
    }
    if (j > 9) {
        break
    }
    odd += j
} while (j < 100)
print(odd)
```

```output
1
5
10
21
25
```

Forgetting the `while` part:

```okayscript error=OS1002
module nowhile

function main() {
    int a = 0
    do {
        a += 1
    }
    print(a)
}
```

```text
nowhile.okay:8:5: error OS1002: expected `while (condition)` after the body of `do`, found 'print'
        print(a)
        ^
```

## repeat

Status: **Implemented** in the native compiler (linux-x64, linux-arm64, windows-x64; since 2026-12-08, design note
section 112) and in the script VM (`okayscript script` and the engine; since 2026-12-10, design note section 125), the
same two forms with the same rules. In the VM the count's checks run while the program runs: a count that is not a
whole number stops it at that line.

- `repeat N { ... }` runs the block N times. N is any whole-number expression; it is worked out once, before the first
  round. Zero or a negative N runs the block no time. It is the same loop as `for i in 0..N { ... }` without a name for
  the round's number, so it costs the same.
- `repeat { ... } until (condition)` runs the block, then tests the condition; it stops once the condition is `true`.
  The block always runs at least once. It is `do { ... } while (!(condition))`: `continue` jumps to the condition and
  `break` leaves the loop.
- Both need a block (`{ ... }`). The count is read like the head of `for i in a..b`: the `{` after it starts the block,
  so `repeat grid.cells {` works, and a struct literal in the count goes in parentheses (`repeat (P { n = 2 }).n {`).
- `repeat` is a word only at the start of a statement followed on the same line by `{` or a count, so it stays usable
  as a name: `int repeat = 2`, `repeat += 1`, `e.repeat`.
- A count that is not a whole number is OS2002 (`` `repeat` needs a whole number of times ``); a condition that is not
  a `bool` is OS2012; `repeat { }` without `until (condition)` after the block is OS1002.

```okayscript run
module repeats

function main() {
    int stars = 0
    repeat 3 {
        stars += 1
    }
    print(stars)

    // the count is read once, before the block changes `turns`: 2 rounds
    int turns = 0
    repeat turns + 2 {
        turns += 10
    }
    print(turns)

    repeat 0 {
        print("never")
    }

    // repeat until: the block runs first, then the condition decides
    int n = 1
    repeat {
        n = n * 2
    } until (n > 100)
    print(n)

    int once = 0
    repeat {
        once += 1
    } until (true)
    print(once)
}
```

```output
3
20
128
1
```

Forgetting the `until` part:

```okayscript error=OS1002
module nountil

function main() {
    int a = 0
    repeat {
        a += 1
    }
    print(a)
}
```

```text
nountil.okay:8:5: error OS1002: expected `until (condition)` after the body of `repeat { }` (or a count before the body: `repeat 3 { }`), found 'print'
        print(a)
        ^
```


The same program file runs both ways and prints the same (a script, then a compiled program):

```okayscript vm
int k = 0
repeat 2 {
    k += 1
}
repeat {
    k *= 3
} until (k > 20)
for i in k..k + 2 {
    print(i)
}
```

```output
54
55
```

```okayscript run
int k = 0
repeat 2 {
    k += 1
}
repeat {
    k *= 3
} until (k > 20)
for i in k..k + 2 {
    print(i)
}
```

```output
54
55
```

## foreach

Status: **Implemented** for arrays, slices, `string_view`, `List`, `Map` (`foreach (key, value in map)`), a range
(`foreach (i in 0..n)`), a struct with `Next() -> T?` (round E5) and [queries](Arrays-and-Collections#queries) (round
E6). `foreach (ref x in xs)` changes each item in place (a List, an array or a slice; round E6).

- `foreach (x in e)` gives each item; `foreach (i, x in e)` also its index (an `unsigned long`; for a `string_view` the byte offset of
  each character). `var` may be written before either name.
- The names are read-only (OS2006). An item that needs cleanup is only lent: it cannot be moved out (OS2057).
- An array literal can be the collection: `foreach (v in [7, 8]) print(v)`.

```okayscript run
int[4] a = [3, 1, 4, 1]
int sum = 0
foreach (v in a) {
    sum += v
}
print(sum)
foreach (i, v in a[1..3]) {
    print(i)
    print(v)
}
foreach (c in "hé") {
    print(c)
}
foreach (v in [7, 8]) print(v)
```

```output
9
0
1
1
4
h
é
7
8
```

## break and continue

Status: **Implemented**.

`break` leaves the innermost loop or `switch`. `continue` goes to the next round of the innermost loop (in a `for`, it
runs the step first). Outside a loop (or, for `continue`, inside a `switch` that is not in a loop) they are OS2024.
To leave or go on with a loop further out, give that loop a name (next section).

```okayscript run
int k = 0
while (true) {
    k++
    if (k == 2) {
        continue
    }
    if (k > 4) {
        break
    }
    print(k * 10)
}
```

```output
10
30
40
```

## Named loops

Status: **Implemented** in the native compiler (design note 116, 2026-12-09) and, since 2026-12-10 (design note
137), in the script VM with the same rules and OS2260 messages (cleanup is the VM's own: it has no `defer`).

A loop gets a name with `name:` before it (`for`, `foreach`, `while`, `do` and `repeat`; the name and the `:` on one
line, the loop after them or on the next line). Inside it, also inside inner loops and `switch`es, `break name` leaves
that loop and `continue name` starts its next turn (after the step of a `for`). The name is written on the line of the
`break` or `continue`, and also works after `catch` (`F(x) catch continue rows`).

```okayscript run
int found = -1
rows: for y in 0..4 {
    for x in 0..4 {
        if (x > y) continue rows       // the rest of this row is skipped
        if (y * x == 6) {
            found = y * 10 + x
            break rows                 // both loops end here
        }
    }
}
print(found)
```

```output
32
```

Everything the loops in between own is cleaned up on the way out, and their `defer`s run, the innermost first, the
same as when each loop is left on its own:

```okayscript run
struct Noisy {
    public int id
    destructor() {
        print($"cleanup {id}")
    }
}

walk: for y in 0..3 {
    Noisy row = Noisy { id = y }
    defer print($"row {y} left")
    for x in 0..3 {
        defer print($"cell {y}{x} left")
        if (y == 1) break walk
    }
}
print("done")
```

```output
cell 00 left
cell 01 left
cell 02 left
row 0 left
cleanup 0
cell 10 left
row 1 left
cleanup 1
done
```

The rules:

- A loop's name is only seen by `break` and `continue` inside that loop. It is not a variable: a variable may have the
  same name, and a later loop may use the name again.
- Two loops, one inside the other, cannot have the same name (OS2260).
- `break name` or `continue name` with no loop of that name around it is OS2260. A loop outside a lambda or a `defer`
  does not count: code cannot leave a lambda that way, and a `defer` cannot leave its own block (OS2184).
- A name before anything but a loop (`check: if (..)`) is OS2260. There is no `goto`.
- A plain `break` inside a `switch` leaves the `switch`; `break name` leaves the named loop around it.
- It works while compiling too (a constant made by a function with named loops).
- The script VM (since 2026-12-10, design notes 137 and 141) has the same names, messages and checks, made while it
  reads the script, so a mistake in a function that never runs is still refused.

```okayscript error=OS2260
module names

function main() {
    rows: for y in 0..3 {
        for x in 0..3 {
            if (x == y) break cols
        }
    }
}
```

```text
names.okay:6:31: error OS2260: no loop around this `break` is named `cols` (a loop is named with `cols: for ..` before it)
                if (x == y) break cols
                                  ^
```

## switch

Status: **Implemented** (a jump table for dense integer cases since 2026-12-03).

```text
switch (value) {
    case 1, 2:
        statements
    case 3:
        statements
    default:
        statements
}
```

- The value is an integer, a `char` or a plain enum (a `bool`, float or `string_view` is OS2012; use `match` for those).
- `case` values are constants (OS2020), each used once (OS2025), and at most one `default` (OS2025).
- **No fall-through**: each case runs only its own statements and leaves the `switch`. A case needs at least one
  statement (OS2026); write `case 1, 2:` to share one body, and `{}` for a case that does nothing.
- `break` inside a `switch` leaves the `switch`.
- The script VM (`okayscript script`) does the same since 2026-12-10 (design note 128): no fall-through, `case 1, 2:`
  shares a body; it also takes `case 1: case 2:` (a case with no statements shares the next one's). The engine's
  game scripts do the same since 2026-12-10 (design note 136): no script runs on into the next case any more.

```okayscript run
enum Dir : unsigned char { North, East, South, West }

for (int v = 1; v <= 4; v++) {
    switch (v) {
        case 1, 2:
            print("small")
        case 3:
            print("three")
        default:
            print("other")
    }
}
char ch = 'b'
switch (ch) {
    case 'a': print("a")
    case 'b': print("b")
    default: {}
}
Dir d = Dir.South
switch (d) {
    case Dir.North: print("up")
    case Dir.South: print("down")
    default: print("sideways")
}
```

```output
small
small
three
other
b
down
```

## match

Status: **Implemented** (the script VM since 2026-12-10, design note 138, with every pattern below except an enum
case with values, which script files do not have).

```text
match (value) {
    pattern => statement
    pattern if condition => statement
    ...
}
```

- `match` is a statement (it does not give a value). The value can be an enum (plain or with data), an integer, a
  `char`, a `bool` or a `string_view`.
- Arms are tried from the top; the first whose pattern fits (and whose `if` guard is true) runs. An arm ends at a line
  break, `;` or `,`; its body is one statement or a `{ }` block.
- Patterns: `_` (anything), a name (takes the value: `n => print(n)`), a literal (`0`, `-1`, `'a'`, `"yes"`,
  `true`), a case of an enum (`Dot`, `Shape.Dot`), and a case with patterns for its data (`Rect(w, _)`,
  `Rect(w, h)`); patterns nest.
- **Coverage**: every possible value must have an arm, or it is OS2050, which names what is missing (for numbers and
  strings this means a `_` or name arm). An arm that can never be reached is OS2051. A case that does not exist or the
  wrong number of data patterns is OS2052.
- Names bound by a pattern borrow the data: they are read-only and cannot be moved out (OS2057).

```okayscript run
enum Shape {
    Circle(double r),
    Rect(double w, double h),
    Dot
}

function Area(Shape s) -> double {
    match (s) {
        Circle(r) => return 3.0 * r * r
        Rect(w, h) if w == h => return w * w
        Rect(w, h) => return w * h
        Dot => return 0.0
    }
}

function Describe(int n) {
    match (n) {
        0 => print("zero")
        1 => print("one")
        _ => print("many")
    }
}

print(Area(Shape.Circle(1.0)))
print(Area(Shape.Rect(2.0, 2.0)))
print(Area(Shape.Rect(2.0, 3.0)))
print(Area(Shape.Dot))
Describe(0)
Describe(7)
match ("yes") {
    "yes" => print(true)
    _ => print(false)
}
```

```output
3.0
4.0
6.0
0.0
zero
many
true
```

A missing case:

```okayscript error=OS2050
module missing

enum Color { Red, Green, Blue }

function main() {
    Color c = Color.Green
    match (c) {
        Red => print("red")
        Green => print("green")
    }
}
```

```text
missing.okay:7:5: error OS2050: this `match` does not cover Color.Blue
        match (c) {
        ^
```

## if and match as values

Status: **Implemented** in the native compiler (linux-x64, linux-arm64, windows-x64), expressiveness round E1
(2026-12-05). The script VM has `match` as a value (design note 138) and `if` as a value (design note 143) since
2026-12-10; it also has `a ? b : c`.

`if (condition) a else b` gives a value wherever one is wanted; `else` is required (OS2103) and `else if` chains are
allowed. `match (value) { pattern => value ... }` gives the value of the arm that fits, with the same coverage (OS2050)
and reachability (OS2051) checks as the statement; arms end at a new line or a `,`. Both branches (every arm) give one
type: the type wanted where the value goes, or else the type of the first branch that is not a bare literal (a literal
takes it); a different type is OS2002. Only the taken branch is worked out. What a branch gives moves into the result,
so a variable moved by one branch counts as moved after it (OS2059). A branch or an arm may be `throw E.Case`, which
gives no value. A `string_view` or slice result may not look into a new value made in the branch (it ends with the
branch: OS2108).

Patterns may be ranges of whole numbers or characters: `'a'..='z'` includes its high end, `0..10` does not. An ASCII
character literal is a byte where an `unsigned char` is wanted, so `match` on bytes can use `'+'` and `'0'..='9'`.

The generated code is the statement form's: `return if (a > b) a else b` compiles to the same instructions as
`if (a > b) { return a } return b`, and a `match` value whose arms are literals is dispatched like a `switch` (a jump
table when the values are close together).

```okayscript run
module values

enum Shape {
    Circle(double r),
    Rect(double w, double h)
}

enum LexError { Unexpected }

function Area(Shape s) -> double {
    return match (s) {
        Circle(r) => r * r * 3.0
        Rect(w, h) => w * h
    }
}

function Kind(unsigned char c) -> string_view {
    return match (c) {
        'a'..='z' => "letter"
        '0'..='9' => "digit"
        _ => "other"
    }
}

function Sign(long v) -> int {
    return if (v < 0) -1 else if (v == 0) 0 else 1
}

function Digit(unsigned char c) -> long throws LexError {
    return if (c >= '0' && c <= '9') (c - '0') as long else throw LexError.Unexpected
}

function main() {
    print(Area(Shape.Rect(2.0, 3.0)))
    print(Kind('q'))
    print(Kind('7'))
    print(Sign(-40))
    print(Digit('7') catch -1)
    print(Digit('x') catch -1)
}
```

```output
6.0
letter
digit
-1
7
-1
```

```okayscript error=OS2103
module m

function main() {
    long x = 3
    long y = if (x > 2) 10
}
```

## when: choices made while compiling

Status: **Implemented** (linux-x64, linux-arm64, windows-x64; since 2026-12-03, design note section 48). This is how
a program picks code per operating system, CPU or build kind; there is no text preprocessor (`#ifdef`).

```text
when CONDITION { items or statements } [else when CONDITION { ... }] [else { ... }]
```

- **The build constants.** `os` is `linux`, `windows` or `web` (wasm32, since 2026-12-12), and `arch` is `x64`,
  `arm64` or `wasm32`; both come from
  `okayscript build --target`. `release` is true with `--release`, `debug` is true without it. `panic_hook` is true
  with `--panic-hook`, and `object` is true in an object for a C or C++ program (`--emit obj`, `--emit runtime`), whose
  C library owns the threads (okay.thread uses it, design note 96). `freestanding` is true in a `--freestanding`
  build (no operating system layer, design note 123; `object` is false there). `hosted` is true in a linux-x64 program
  that loads libraries (one that imports okay.dylib, 2026-12-12): it starts through the C library, which owns the
  threads ([Native Library Interoperability](Native-Library-Interoperability#loading-libraries-while-running)).
- **Build flags** (2026-12-10, design note 157): a top-level `const bool NAME = true` (or `false`) of the file is a
  flag a condition may test (`when LOGGING`); `okayscript build -D LOGGING=true` (or `-D LOGGING`) sets it for one
  build, and `-D NAME=VALUE` sets any top-level constant of the program file (a number, text). A `-D` with no such
  constant is OS2099, a value that does not suit its type OS2002.
- **`os` and `arch` are values too** (2026-12-10, design note 157): `print(os)` writes `linux`, `windows` or `web`, and
  `if (os == "windows")` is an ordinary test (a name the program declares itself comes first).
- **The script VM** (`okayscript script`, 2026-12-10) reads `when` too, with what it runs on (`os`, `arch`; `debug` is
  true, `release`, `panic_hook`, `object`, `freestanding` and `hosted` false) and the file's `const bool` flags; it skips the
  other blocks. It has no `-D`.
- **A condition** is made only of `os == v`, `os != v`, `arch == v`, `arch != v`, `release`, `debug`, `panic_hook`,
  `object`, `freestanding`, `hosted`, the file's `const bool` flags, `!`, `&&`, `||`
  and parentheses. Any other name, or a value the constant does not have (a typo such as `linxu`), is refused
  (OS2099), so a misspelling cannot quietly turn a branch off.
- **Where.** At the top of a file, among the items (functions, structs, constants, module variables, nested `when`;
  not `import`, which stays at the top of the file: OS2099). And as a statement inside a function, where the kept
  branch is a block of its own: names declared in it end with it (OS2001 after it).
- **Which branch.** The first branch whose condition is true is kept; if none is true and there is no `else`,
  nothing is kept.
- **Parsed, not checked.** Every branch is parsed, so a syntax error anywhere is an error on every target. Only the
  kept branch is checked and compiled, so another branch may call what only another target has.
- `when` is not a reserved word: it has this meaning only at the start of an item or a statement, followed by a name,
  `!` or `(`. A variable may still be called `when`.
- `okayscript check` reads the file as a debug build for its `--target` (default linux-x64; `check` has no
  `--release`). The editor's language server (`okayscript lsp`) always reads the file as a linux-x64 debug build.

```okayscript run
// At the top of a file: whole items for one target.
when os == windows {
    const long kSep = 92                  // '\'
    function OsName() -> string_view {
        return "windows"
    }
} else when os == linux {
    const long kSep = 47                  // '/'
    function OsName() -> string_view {
        return "linux"
    }
}

// A branch that is not taken is parsed but not checked, so it may name what exists only on another target.
when os == windows && arch == arm64 {
    function NotBuiltAnywhereYet() {
        NoSuchFunction()
    }
}

print(OsName())
print(kSep)
// Inside a function: a block of its own.
when debug {
    print("debug build")
} else {
    print("release build")
}
when arch == arm64 {
    print("arm64")
} else when !(os == linux) {
    print("x64, not linux")
} else {
    print("x64 linux")
}
```

```output
linux
47
debug build
x64 linux
```

The same program built with `--release` prints `release build` on its third line; built with
`--target windows-x64` it prints `windows` and `92`.

A misspelled value:

```okayscript error=OS2099
module whentypo

function main() {
    when os == linxu {
        print("never")
    }
}
```

```text
whentypo.okay:4:16: error OS2099: `linxu` is not a value of `os` (linux, windows or web)
        when os == linxu {
                   ^
```


```okayscript run
const bool VERBOSE = false

when VERBOSE {
    function Note(string_view s) {
        print($"note: {s}")
    }
} else {
    function Note(string_view _s) {
    }
}

Note("starting")
print(os == "linux" || os == "windows")
```

```output
true
```

## Typed errors: throws, try, catch

Status: **Implemented** (all three targets, and in `--emit obj` objects).

A function that can fail says so with `throws E`, where `E` is an **error enum**. Errors are ordinary return values
(no exceptions, no unwinding, no cost when nothing fails), and the compiler makes sure no error is ignored.

| Form | Meaning |
|---|---|
| `function F(..) -> R throws E { .. }` | F can fail with an error of type `E` |
| `throw E.Case` | fail: the error goes to the enclosing `try` block, or out of the function |
| `try F(args)` | call F; if it fails, pass the error on the same way as `throw` |
| `F(args) catch value` | call F; if it fails, use `value` instead (worked out only then) |
| `try { .. } catch (E name) { .. }` | an error from a `try` call or `throw` in the first block runs the second, with the error in `name` |
| `try { .. } catch (A a) { .. } catch (B b) { .. }` | several clauses, one per error type: an error goes to the clause of its type (since 2026-12-12, design note 211) |

Rules:

- `E` is an enum, plain or with data. A plain enum with a 64-bit base (`enum E : long`) is refused (OS2093: give it 32
  bits or fewer); any other type is refused too (OS2093: "an error type is an enum whose cases say what went wrong").
  The cases may carry any data, of any size, and may own something (a `string`, a `Box`). An error of up to 8 bytes
  that owns nothing comes back in a register; a larger one, or one that owns something, is written into a slot the
  caller gives (no heap, no tables, no unwinding; design note sections 52 and 54).
- A call of a function that throws must have `try` or `catch` (OS2090: "the error cannot be ignored"). `try` on a call
  that cannot fail, or a `try` block in which nothing can fail, is OS2094.
- `try` and `throw` must give exactly the type that the enclosing `try` block catches or the function throws
  (OS2092). To change an error's type, catch it and `throw` another one.
- `try` or `throw` where nothing takes the error (a function without `throws`, outside a `try` block) is OS2091.
- `F(..) catch value` needs F to have a result; for a `void` function, or a function with a `ref` result, use a `try`
  block (OS2090).
- **What may throw** (each since 2026-12-03/04, design note sections 49 to 54): ordinary functions and methods;
  interface methods (the struct's method that implements one must say the same `throws E`, or neither throws:
  OS2095); function values and lambdas whose type says so (`(long) => long throws E`; a lambda made for a plain
  function type that uses `throw` or `try` is OS2091); functions with a `ref` result; and `main` (see below).
- **What cannot throw** (OS2095): `export "C"` functions and `extern "C"` declarations (C sees no error of ours), C
  function pointers, a constructor (write a function that makes the value and throws), a destructor (it runs on every way out),
  and a function started with `spawn` (a thread has no caller to pass the error to).
- An owned error is cleaned up like any value: `F(..) catch value` drops the error it does not use, and the name in
  `catch (E e)` owns it until the end of its block (unless the block moves it on with `throw e`).
- Cleanups of the `try` block run before the `catch` block. A panic is not an error: no `catch` sees it.
- `okay.fs` and `okay.os` functions throw `os.IoError`.

```okayscript run
enum ParseError {
    Empty,
    BadChar(int at)
}

function ParseDec(string_view s) -> long throws ParseError {
    if (s.length == 0) {
        throw ParseError.Empty
    }
    long v = 0
    foreach (i, c in s) {
        if (c < '0' || c > '9') {
            throw ParseError.BadChar(i as int)
        }
        v = v * 10 + ((c as unsigned int) - 48) as long
    }
    return v
}

function Sum(string_view a, string_view b) -> long throws ParseError {
    return try ParseDec(a) + try ParseDec(b)
}

function Show(string_view s) {
    print(ParseDec(s) catch -1)
    try {
        print(try Sum(s, "1"))
    } catch (ParseError e) {
        match (e) {
            Empty => print("empty")
            BadChar(at) => print(at)
        }
    }
}

Show("41")
Show("")
Show("4x")
```

```output
41
42
-1
empty
-1
1
```

Ignoring an error:

```okayscript error=OS2090
module ignored

enum E { Bad }

function Get(int v) -> int throws E {
    if (v < 0) {
        throw E.Bad
    }
    return v
}

function main() {
    print(Get(1))
}
```

```text
ignored.okay:13:11: error OS2090: `Get` can fail with E, and the error cannot be ignored: write `try Get(..)` to pass it on, or `Get(..) catch value` to use a value instead
        print(Get(1))
              ^
```

Fix: `print(Get(1) catch 0)`, or a `try { print(try Get(1)) } catch (E e) { ... }` block.

Errors with data, an interface method, a lambda and a `ref` result that throw:

```okayscript run
// An error with a lot of data (24 bytes here) and one that owns a String: both are allowed.
enum ParseError {
    Empty,
    At(long line, long col),
    Named(string what),
}

// An interface method that throws: its implementations must say the same.
interface Source {
    function Read(this, long i) -> long throws ParseError
}

struct Table : Source {
    public long size
    public function Read(this, long i) -> long throws ParseError {
        if (i >= size) {
            throw ParseError.At(i, 7)
        }
        return i * 10
    }
}

function Pull(Source s, long i) -> long throws ParseError {
    return try s.Read(i)
}

// A `ref` result with an error: the place can be changed through `try`.
function Slot(ref List<long> xs, unsigned long i) -> ref long throws ParseError {
    if (i >= xs.Length()) {
        throw ParseError.Named(string("no such slot"))
    }
    return xs.At(i)
}

function Report(ParseError e) {
    match (e) {
        Empty => print("empty")
        At(line, col) => print(line * 100 + col)
        Named(what) => print(what.AsStr())
    }
}

Table t = Table { size = 2 }
try {
    print(try Pull(t, 1))
    print(try Pull(t, 3))
} catch (ParseError e) {
    Report(e)
}

// A lambda that throws: its type says `throws ParseError`.
(long) => long throws ParseError half = (v) => {
    if (v % 2 != 0) {
        throw ParseError.Empty
    }
    return v / 2
}
print(half(10) catch -1)
print(half(7) catch -1)

List<long> xs = List<long>()
xs.Push(5)
try {
    try Slot(ref xs, 0) += 10
    print(xs.Get(0))
    try Slot(ref xs, 3) += 1
} catch (ParseError e) {
    Report(e)
}
```

```output
10
307
5
-1
15
no such slot
```

### finally

Status: **Implemented** (2026-12-12, design note 212) in compiled programs; the script VM has always had it.

`try { .. } finally { .. }` (with or without `catch` clauses before `finally`) runs the `finally` block however the
`try` block is left: at its end, by an error a clause takes or one that goes on, by `return`, `break` or `continue`. In
compiled programs it is exactly a `defer` of the block (`{ defer { .. }; try { .. } catch .. }`), so a `finally` block
may not leave itself (`return`, or `break` out of it, OS2184), as a `defer` may not; `okayscript script` refuses the
same.

```okayscript run
function Early(long n) -> long {
    try {
        if (n > 0) {
            return n * 10
        }
    } finally {
        print("left")
    }
    return 0
}

print(Early(4))
```

```output
left
40
```

### Several catch clauses

Status: **Implemented** (2026-12-12, design note 211), in compiled programs and `okayscript script`.

A `try` block may have one `catch` clause per error type: an error goes to the clause of its type, and an error thrown
inside a clause goes on to the `try` around it (not to another clause of the same block). Each clause needs something
in the block that can fail with its type (OS2094, at that clause); the same type twice is OS2004; an error of a type no
clause takes is OS2092 ("this `try` block catches A, B").

```okayscript run
enum ReadError {
    Missing,
    TooLong(long length),
}
enum ParseError {
    NotANumber,
}

function Read(long n) -> long throws ReadError {
    if (n == 0) {
        throw ReadError.Missing
    }
    if (n > 100) {
        throw ReadError.TooLong(n)
    }
    return n
}

function Parse(long n) -> long throws ParseError {
    if (n % 2 == 1) {
        throw ParseError.NotANumber
    }
    return n / 2
}

function Load(long n) {
    try {
        long v = try Read(n)
        print(try Parse(v))
    } catch (ReadError e) {
        print($"read: {e.Name()}")
    } catch (ParseError e) {
        print($"parse: {e.Name()}")
    }
}

Load(8)
Load(0)
Load(500)
Load(7)
```

```output
4
read: Missing
read: TooLong
parse: NotANumber
```

### Leaving on an error: catch return, catch continue, catch break

Status: **Implemented** in the native compiler (all three targets), expressiveness round E1 (2026-12-05). Not in the
script VM.

`F(x) catch return v` returns `v` from the function when `F` fails (the error is dropped); `catch continue` and
`catch break` go on with the next round of the loop, or leave it. Otherwise the call's value is used. They are checked as
those statements are (`return` needs the function's result type, OS2002 or OS2017; `break` outside a loop is OS2024).

### Errors made from other errors: from cases

Status: **Implemented** in the native compiler (all three targets), expressiveness round E1, and in `okayscript script`
since 2026-12-12 (design note 234).

A case of an error enum written `Case(from E e)` takes the error `E` of a `try` call: in a function (or a `try` block)
whose error type is that enum, `try F()` where `F` throws `E` passes the error on as that case. A `from` case carries one
value, and an enum has one `from` case for each error type (OS2106). `throw` is not converted.

```okayscript run
module leaving

enum ParseError { Empty, BadDigit }
enum AppError {
    Parse(from ParseError e),
    Other
}

function Digit(unsigned char c) -> long throws ParseError {
    return if (c >= '0' && c <= '9') (c - '0') as long else throw ParseError.BadDigit
}

function Prefix(string_view s) -> long {
    long v = 0
    for (unsigned long i = 0; i < s.length; i++) {
        long d = Digit(s[i]) catch break
        v = v * 10 + d
    }
    return v
}

function First(string_view s) -> long throws AppError {
    if (s.length == 0) {
        throw AppError.Other
    }
    return try Digit(s[0])
}

function main() {
    print(Prefix("42abc"))
    print(First("7") catch -1)
    try {
        print(try First("x"))
    } catch (AppError e) {
        match (e) {
            Parse(p) => print("parse error")
            Other => print("other")
        }
    }
}
```

```output
42
7
parse error
```

### A main that throws

`function main() throws E` and `function main() -> int throws E` are allowed. When an error leaves `main`, the cleanups a `return`
would run happen first, then the program writes the error's case and the place it left from on standard error and
ends with exit code **1** (a panic ends with 70). A `main` that throws and does not fail ends as any `main` does.

The top-level code of a program file works the same way without writing `throws` (design note 65): it takes the type
of the first error that leaves it (a `try` call or a `throw` outside any `try { } catch` block), and a second error
type is OS2092 (`the top-level code throws E`). The example below is such a program; written with `function main()
-> int throws LoadError` around the same statements it behaves the same.

```okayscript run exit=1
enum LoadError {
    Missing,
    TooBig(int size),
}

function Load(long n) -> long throws LoadError {
    if (n > 3) {
        throw LoadError.TooBig(n as int)
    }
    return n * 10
}

print(try Load(2))
print(try Load(5))
print("not reached")
```

```output
20
```

Standard error:

```text
error: `main` ended with the error LoadError.TooBig
  at main.okay:14:11
```

## Panics

Status: **Implemented** (`okayscript script` too: the same panics and messages, exit code 70, and `panic("..")` since
2026-12-10, design note 143).

A panic is a bug found while the program runs. The program writes `panic: <message>` and a stack trace (one
`  at function (file:line:col)` line per call, innermost first (functions are named with their module,
`trace.Pick`; `main` is plain `main`), at most 20, then `  ... N more frames`) to standard
error and ends with exit code 70. On another thread the first line is `panic in thread N: <message>`. Panics cannot be
caught. `panic(message)` makes one by hand; a function may end with it. The message is any text: a literal, a
`string_view` or `string` variable, or `$".."` worked out when the panic happens (since 2026-12-12, design note 211;
before, only a literal). A number or another type is OS2002 ("expected string_view, found long"). The same in
`okayscript script`.

```okayscript panic
function Check(long id, long limit) {
    if (id > limit) {
        panic($"id {id} is over the limit {limit}")
    }
}

Check(3, 10)
Check(12, 10)
```

```text
panic: id 12 is over the limit 10
  at limits.Check (limits.okay:3:9)
  at main (limits.okay:8:1)
```

```okayscript panic
function Pick(int[3] a, int i) -> int {
    return a[i]
}

int[3] a = [1, 2, 3]
print(Pick(a, 1))
print(Pick(a, 7))
```

```output
2
```

```text
panic: index out of bounds (index 7, length 3)
  at trace.Pick (trace.okay:2:13)
  at main (trace.okay:7:7)
```

The full list of panic messages is on [Common Errors and Solutions](Common-Errors-and-Solutions#runtime-panics).
`--release` builds may inline small functions, and an inlined call has no line of its own in the trace.

## unsafe functions

Status: **Implemented**.

`unsafe function Name(..) -> R` marks a function whose callers must be inside an `unsafe` block (OS2009 otherwise). Inside it,
pointer operations are allowed without another block. Use it for functions that take raw pointers and trust them.

```okayscript run
unsafe function Peek(ptr<int> p) -> int {
    return *p
}

int x = 7
unsafe {
    print(Peek(&x))
}
```

```output
7
```

Sources: `okayscript/native/src/ModuleParser.cpp` (statements, parameters, lambdas, patterns),
`okayscript/native/src/Check.cpp` (modes, defaults, coverage, error rules), `okayscript/okay/core.okay` (`PanicSite`,
the panic text), `okayscript/native/tests/run/` (`methods_ref_params`, `default_args`, `generics_*`, `closures`,
`switch_*`, `enum_match`, `err_*`, `foreach_forms`), `okayscript/native/tests/bad/`, `okayscript/native/tests/panic/`,
and `docs/scripting/okayscript_systems_design.md` sections 16, 22, 29, 35 and 45.
