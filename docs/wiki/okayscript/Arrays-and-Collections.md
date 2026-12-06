# Arrays and Collections

OkayScript has three built-in ways to hold many values of one type, and three standard-library collections. A
**fixed array** `T[N]` holds exactly N values inline (no heap). A **slice** `T[]` is a view of part of an array, used to
pass arrays of any length to a function. A **`string_view`** is read-only UTF-8 text that can be indexed by byte. On the heap,
`List<T>` is a growable array, `Map<K, V>` a hash table, and `string` growable text. This page covers each one: how
to make it, read it, change it and walk it, what is checked, what panics, and what the compiler refuses, and the
queries that filter, convert and total any of them in one loop.

All of it is **Implemented** on linux-x64, linux-arm64 and windows-x64, for module files (compiled with
`okayscript build`). `List`, `Map`, `string` and `Box` are part of the prelude: no `import` is needed.

## Contents

- [Fixed arrays: T\[N\]](#fixed-arrays-tn)
- [Slices: T\[\]](#slices-t)
- [Ranges](#ranges)
- [foreach](#foreach)
- [string_view as bytes and characters](#string_view-as-bytes-and-characters)
- [List](#list)
- [List and Map literals, and the familiar names](#list-and-map-literals-and-the-familiar-names)
- [Sorting](#sorting)
- [Map](#map)
- [Map keys and hashing](#map-keys-and-hashing)
- [string](#string)
- [Collections of values that need cleanup](#collections-of-values-that-need-cleanup)
- [Queries](#queries)
- [Which one to use](#which-one-to-use)
- [Not done yet](#not-done-yet)
- [Sources](#sources)

## Fixed arrays: T[N]

**Status: Implemented.**

`int[5] a` is five `int` values side by side. The size N must be known while compiling: a number or a `const`
(OS2020 for a variable), at least 1 (OS2021). One array type may hold at most 1 MiB; arrays live in the stack frame,
inside other values, or in the program's data (module variables).

- An array without a value starts as zeros (every element). An array of a type that cannot start as zeros (a `string`,
  which is made by its constructor) must be given a value (OS2054).
- An **array literal** is `[1, 2, 3]`; its length must match the array's (OS2002). Literals nest:
  `var m = [[1, 2], [3, 4]]` is an array of two arrays of two numbers, read as `m[1][0]`.
- `a.length` is N (an `unsigned long`); it cannot be assigned (OS2019).
- `a[i]` reads or writes one element. Any whole-number type may be the index. An index outside 0..N-1 is a panic
  (`index out of bounds`); a constant index outside the range is refused while compiling (OS2023).
- Assigning or passing an array **copies** it (all N elements), unless its elements need cleanup (then it moves).
- Arrays cannot be compared with `==` (OS2012).

```okayscript run
const N = 5

int[N] a
for (int i = 0; i < 5; i++) {
    a[i] = i * 3
}
print(a[4])
print(a.length)
int[5] b = a          // a copy
b[0] = 100
print(a[0])
print(b[0])
a[2] += 10
a[3]++
print(a[2] + a[3])
var grid = [[1, 2, 3], [4, 5, 6]]
print(grid.length)
print(grid[1].length)
print(grid[1][2])
bool[3] flags          // zeros: false
print(flags[1])
```

```output
12
5
0
100
26
2
3
6
false
```

```okayscript panic
int[3] a = [1, 2, 3]
int i = 5
print(a[i])
```

```text
panic: index out of bounds (index 5, length 3)
  at main (main.okay:3:8)
```

## Slices: T[]

**Status: Implemented** (parameters, locals, struct fields and results; round E6 added the last two).

A slice `int[]` is a view: a pointer to the first element it sees and a length. It does not own the elements;
changing an element through a slice changes the array it looks at. An array goes wherever a slice is wanted, so one
function can take arrays of every length.

- `s.length` is the number of elements; `s[i]` is checked like an array index.
- A slice of a slice is another view of the same array.
- A slice can be a parameter, a local, a **struct field** and a **result**, under the view rule
  ([Memory Management](Memory-Management)): a function returns only slices of what its caller gave it (OS2157), a slice
  is kept only where what it looks into lives at least as long (OS2156), and a slice of a `List` cannot be used after
  the List changes (OS2155: its items may have moved). Changing an array's items does not end its slices (they stay
  where they are). A class object cannot hold a slice (OS2161).
- An array literal can be given where a slice is wanted (`Sum([1, 2, 3])`); its items live as long as the function.
- `list.Items()` is a List's items as a slice. In `unsafe` code, `p[a..b]` makes a slice from a pointer (nothing is
  checked). `s.Data()` is a slice's first item as a pointer (round E8, as on a `string_view`): taking it is safe, using
  it needs `unsafe`; it is for a hot loop after the slice's length has been checked once.

```okayscript run
function Fill(int[] s, int v) {
    for (unsigned long i = 0; i < s.length; i++) {
        s[i] = v + (i as int)
    }
}

function Sum(int[] s) -> int {
    int t = 0
    foreach (x in s) {
        t += x
    }
    return t
}

int[6] a
Fill(a, 10)             // a is 10 11 12 13 14 15
print(Sum(a))
int[] mid = a[1..4]     // 11 12 13
print(mid.length)
print(Sum(mid))
mid[0] = 0              // changes a[1]
print(a[1])
print(Sum([4, 5, 6]))
```

```output
75
3
36
0
15
```

A slice as a result and as a field (round E6):

```okayscript run
struct Window {
    long[] items
    unsigned long at
}

function Middle(long[] s) -> long[] {
    return s[1..s.length - 1]
}

long[5] a = [1, 2, 3, 4, 5]
long[] m = Middle(a)
print(m.length)
var w = Window { items = a[2..], at = 0 }
print(w.items[0])
List<long> l = List<long>()
l.Push(7)
l.Push(8)
print(Middle(l.Items()).length)
```

```output
3
3
0
```

```okayscript error=OS2157
function Make() -> long[] {
    long[3] a = [1, 2, 3]
    return a[..]
}
```

```text
main.okay:3:13: error OS2157: this returns a view of `a`, which ends with this function: return a List (`.ToList()`) instead, or take the items as a parameter
        return a[..]
                ^
```

## Ranges

**Status: Implemented.**

`for i in a..b` walks the whole numbers from `a` up to, not including, `b` (round E6). `b` is worked out once, before
the loop; `i` is read only in the body; its type is the ends' (int when both are literals). `foreach (i in a..b)` is the
same. A range is not a value of its own (OS2161), but it can start a [query](#queries): `(0..n).Convert(..)`.

```okayscript run
for i in 0..3 {
    print(i)
}
long n = 4
long t = 0
for i in 1..n {
    t += i
}
print(t)
```

```output
0
1
2
6
```

`a[from..to]` is the slice from index `from` up to, not including, `to`. Either end may be left out: `a[..2]` (from
the start), `a[4..]` (to the end), `a[..]` (all). Ranges work on arrays, slices and `string_view`s (a range of a `string_view` gives a
`string_view`). An empty range (`a[3..3]`) is allowed.

- A range that runs backwards or past the end is a panic (`slice range out of bounds (range 4..2, length 6)`); with
  constant ends it is refused while compiling (OS2023).
- A range of a `string_view` must start and end on whole UTF-8 characters, or it panics (`string slice not on a character
  boundary`).

```okayscript run
function Sum(int[] s) -> int {
    int t = 0
    foreach (x in s) {
        t += x
    }
    return t
}

int[10] a
for (int i = 0; i < 10; i++) {
    a[i] = i
}
print(Sum(a[..3]))
print(Sum(a[7..]))
print(a[..].length)
int[] s = a[2..9]
int[] t = s[1..5]
print(t[0])
print(a[3..3].length)
string_view word = "hello world"
print(word[6..])
```

```output
3
24
10
3
0
world
```

## foreach

**Status: Implemented** for arrays, slices, `string_view`s, `List`, `Map`, `dynamic` lists and maps, and any struct with
`Next() -> T?` (round E5's walk shape: `text.Split`).

`foreach (v in xs) { ... }` walks an array, a slice, a `string_view`, a `List` or a `dynamic` list or map (a map gives its values in the order the keys were added; [dynamic](Data-Types-and-Variables#dynamic-values-whose-kind-is-known-while-running)). `foreach (i, v in xs)` also names the index (an `unsigned long`).
`foreach (key, value in map)` walks a `Map` (in slot order, as the slot loop does; a Map always gives two names, OS2163).
`var` may be written before the names. The names are read-only (OS2006), and the collection is lent for the whole
body: a List or Map cannot change in the loop (OS2006, its items would move). `break` and `continue` work as in other
loops. A List's items are read in place, with no bounds check per item, so a foreach costs less than the index loop it
replaces.

`foreach (ref x in xs)` names each item itself, to change it in place (a List, an array or a slice); `foreach (k, ref v
in map)` changes a Map's values.

```okayscript run
string_view[3] names = ["ann", "bob", "cy"]
foreach (i, n in names) {
    print(i)
    print(n)
}
int[4] a = [3, 1, 4, 1]
foreach (v in a) {
    if (v == 4) {
        break
    }
    print(v * 10)
}
```

```output
0
ann
1
bob
2
cy
30
10
```

```okayscript run
List<long> l = List<long>()
l.Push(3)
l.Push(4)
foreach (i, x in l) {
    print(i * 10 + x as unsigned long)
}
foreach (ref x in l) {
    x *= 100
}
print(l[1])
Map<string_view, int> ages = Map<string_view, int>()
ages.Set("ann", 31)
ages.Set("bob", 40)
int sum = 0
foreach (name, age in ages) {
    sum += age
}
print(sum)
```

```output
3
14
400
71
```

```okayscript error=OS2163
Map<int, int> m = Map<int, int>()
foreach (v in m) {
    print(v)
}
```

```text
main.okay:2:10: error OS2163: a Map gives a key and a value: write `foreach (key, value in m)`
    foreach (v in m) {
             ^
```

## string_view as bytes and characters

**Status: Implemented.**

A `string_view` is read-only UTF-8 text: a pointer and a length in bytes. `s.length` (or `s.Length()`) is the number of
**bytes**; `s[i]` is the byte at `i` (an `unsigned char`); `foreach (c in s)` walks the **characters** (`char` values, decoded
from UTF-8). A `string_view` cannot be changed (OS2019). See [Data Types and Variables](Data-Types-and-Variables) for `char`
and string literals, and [`okay.text`](Standard-Library-Reference#okaytext-prelude) for `string`.

```okayscript run
string_view s = "héllo"
print(s.length)
print(s[0])
print(s[1])
int chars = 0
foreach (c in s) {
    chars++
}
print(chars)
print(s.Find("ll"))
print(s.StartsWith("hé"))
```

```output
6
104
195
5
3
true
```

## List

**Status: Implemented.**

`List<T>` (from `okay.collections`) is a growable array on the heap. It starts empty, with no memory; the first `Push`
makes room for 4 items, and it doubles each time it is full. A List owns its items: when the List ends, every item is
cleaned up.

| Member | What it does | Panics |
|---|---|---|
| `List<T>()` | an empty list | |
| `function Length(this) -> unsigned long` | the number of items | |
| `function Push(ref this, own T value)` | adds at the end (the value moves in) | |
| `function Pop(ref this) -> T` | takes the last item out | `Pop on an empty List` |
| `function Get(this, unsigned long i) -> ref T` | item i, to read | `index out of bounds (index i, length n)` |
| `function At(ref this, unsigned long i) -> ref T` | item i, to change in place | same |
| `list[i]`, `list[i] = v`, `list[i] += v` | `Get` / `At` through the index operator | same |
| `function Insert(ref this, unsigned long i, own T value)` | puts a value at index i (0 to Length()), moving the rest up | same (i > Length()) |
| `function RemoveAt(ref this, unsigned long i) -> T` | takes item i out, moving the rest down | same |
| `function Swap(ref this, unsigned long i, unsigned long j)` | swaps two items | same |
| `function Clear(ref this)` | cleans up every item; the room stays | |
| `function Reserve(ref this, unsigned long need)` | makes room for at least `need` items in all | |
| `function Sort(ref this)` | ascending by `<` | |
| `function SortBy<F: (T, T) => bool>(ref this, F before)` | in the order a function gives (F is the lambda's own type: the sort calls it directly) | whatever the function panics with |
| `function Items(this) -> T[]` | the items as a slice (round E6), good until the List changes | |

`Get`, `At` and the index give a place, not a copy (a `ref` result): `list.At(i).hp -= 5` changes the item, and the
place is good only inside that statement. An item that needs cleanup cannot be copied out of a List (OS2058): take it
out with `Pop` or `RemoveAt`, or use it in place.

```okayscript run
List<long> l = List<long>()
for (long i = 0; i < 10; i++) {
    l.Push(i * i)
}
print(l.Length())
print(l[9])
l[0] = 1000
l.At(1) += 5
l.Insert(0, -1)
print(l.Get(0))
print(l.RemoveAt(0))
print(l.Pop())
l.Swap(0, 1)
print(l[0])
long total = 0
for (unsigned long i = 0; i < l.Length(); i++) {
    total += l[i]
}
print(total)
l.Clear()
print(l.Length())
```

```output
10
81
-1
-1
81
6
1209
0
```

A list of lists, and a list of `string`s, work the same way; the inner values are cleaned up with the outer List:

```okayscript run
List<List<int>> rows = List<List<int>>()
for (int r = 0; r < 3; r++) {
    List<int> row = List<int>()
    for (int c = 0; c <= r; c++) {
        row.Push(r * 10 + c)
    }
    rows.Push(row)
}
print(rows.Length())
print(rows[2].Length())
print(rows[2][1])
rows.At(0).Push(99)
print(rows[0].Length())

List<string> words = List<string>()
words.Push(string("alpha"))
words.Push(string("beta"))
words.At(0).Append("!")
print(words[0].AsStr())
string last = words.Pop()
print(last.AsStr())
```

```output
3
3
21
2
alpha!
beta
```

```okayscript panic
List<string> l = List<string>()
string s = l.Pop()
```

```text
panic: Pop on an empty List
  at okay.collections.List<string>.Pop (okay/collections.okay:75:13)
  at main (main.okay:2:14)
```

## List and Map literals, and the familiar names

Status: native compiler **Implemented** (linux-x64, linux-arm64, windows-x64; since 2026-12-05, syntax point 5, design
note section 74.2). The script VM has its own literals and names (`[1, 2]`, `{"a": 1}`, Add, Count, ...) but no
`RemoveLast` and no element type checks; the two are not the same language yet.

- `[a, b, c]` where a `List<T>` is wanted (a declared variable, an assignment, an argument, a return, an item of
  another List or Map literal) makes a List with those items, in order; `[]` makes an empty one. Where no List is
  wanted, `[a, b, c]` stays a fixed array (`var a = [1, 2]` is an `int[2]`).
- `{key: value, ...}` makes a `Map<K, V>`: the types come from what is wanted, or else from the first key and value
  (`var m = {"fig": 1.5}` is a `Map<string_view, double>`). A key written twice keeps the later value. `{}` is an
  empty Map, only where a Map type is wanted (otherwise OS2247).
- A literal compiles to the calls written by hand, `List<T>()` then one `Push` per item, or `Map<K, V>()` then one
  `Set` per pair, and the List is made in the variable itself (no copy): `tests/same_code/collection_literals.okay`
  checks the same IR as the hand-written calls on all three targets. Items are worked out in the order written.
- A literal is made while the program runs: it cannot be the value of a module variable or a `const` (OS2247). It can
  be used inside a function that a `const` calls (that function is run while compiling).
- New names beside the old ones (which stay): on List `Add` (Push), `RemoveLast` (Pop), `Count()` (Length),
  `Contains(v)`, `Remove(v)` (the first item equal to v, cleaned up; `false` if none), `Find(test)` (the first item
  for which `test(x)` is true, as `T?`; an item that owns something is copied); `RemoveAt(i)` and `Clear()` were there
  already. On Map `Add(k, v)` (Set: adds, or replaces the value of a key already there), `Count()` (Length),
  `Contains(k)` (Has); `Remove(k)` was there. `Count` is a method, like `Length()`.
- `Contains` and `Remove` compare with the items' own `==`, and `Find` takes a lambda; each is checked only where it is
  used, so a List of items without `==` can still use everything else.

```okayscript run
List<int> xs = [3, 1, 4]
xs.Add(1)
print(xs)
print(xs.Count())
print(xs.Contains(4))
print(xs.Remove(1))
print(xs)
print(xs.Find((x) => x > 3) ?? -1)
print(xs.RemoveLast())
List<List<int>> rows = [[1], [2, 3]]
print(rows[1].Count())

Map<string_view, int> ages = {"ann": 31, "bob": 27}
ages.Add("cy", 40)
print(ages.Count())
print(ages.Contains("bob"))
var prices = {"fig": 1.5, "kiwi": 0.25}
print(prices["fig"] + prices["kiwi"])
```

```output
[3, 1, 4, 1]
4
true
true
[3, 4, 1]
4
1
2
3
true
1.75
```

An empty `{}` where no Map type is known:

```okayscript error=OS2247
var nothing = {}
```

```text
main.okay:1:15: error OS2247: an empty `{}` makes a Map, but its key and value types are not known here: write `Map<K, V> m = {}` or `Map<K, V>()`
    var nothing = {}
                  ^
```

## Sorting

**Status: Implemented.**

`Sort()` sorts into ascending order by `<`, for types that have it: numbers, chars, and structs with a `Compare` method
([Operators](Structures-and-Objects#operators)). `SortBy(before)` takes a function value or a lambda; `before(a, b)`
is `true` when `a` must come before `b`. Both use introsort (quicksort, with heapsort past a depth limit and insertion
sort for short runs), so every input sorts in O(n log n) time. **The sort is not stable**: items that compare equal may
change their order. Items are only swapped, never copied, so a List of `string`s can be sorted.

```okayscript run
struct Player {
    string_view name
    int score
}

List<int> n = List<int>()
n.Push(5)
n.Push(-2)
n.Push(9)
n.Push(0)
n.Sort()
for (unsigned long i = 0; i < n.Length(); i++) {
    print(n[i])
}
List<Player> players = List<Player>()
players.Push(Player { name = "ann", score = 30 })
players.Push(Player { name = "bob", score = 50 })
players.Push(Player { name = "cy", score = 40 })
players.SortBy((a, b) => a.score > b.score)
for (unsigned long i = 0; i < players.Length(); i++) {
    print(players[i].name)
}
```

```output
-2
0
5
9
bob
cy
ann
```

## Map

**Status: Implemented.**

`Map<K, V>` (from `okay.collections`) is a hash table: each key appears once and has one value. It uses open addressing
with linear probing, starts with no memory, takes 8 slots on the first `Set`, and doubles before three quarters of its
slots are in use. A Map owns its keys and values.

| Member | What it does | Panics |
|---|---|---|
| `Map<K, V>()` | an empty map | |
| `function Length(this) -> unsigned long` | the number of keys | |
| `function Set(ref this, own K key, own V value)` | sets the value of `key` (an old value is cleaned up) | |
| `function Has(this, K key) -> bool` | is `key` there? | |
| `function Get(this, K key) -> ref V` | the value, to read | `the Map has no such key` |
| `function At(ref this, K key) -> ref V` | the value, to change in place | same |
| `map[key]`, `map[key] = v`, `map[key] += v` | `Get` / `At` through the index operator: **the key must already be there** | same |
| `function Remove(ref this, K key) -> bool` | removes the key and cleans up its key and value; `false` if it was not there | |
| `function Slots(this) -> unsigned long`, `function Filled(this, unsigned long s) -> bool` | to walk every entry: slots 0 to Slots()-1, the filled ones hold an entry | `index out of bounds` |
| `function KeyAt(this, unsigned long s) -> ref K`, `function ValueAt(ref this, unsigned long s) -> ref V` | the key and value in a filled slot | `this slot of the Map is empty` |

`map[key] = v` does **not** add a key (it panics when the key is missing); use `Set` to add. A lookup that may miss is
`Has` then `Get` (two searches; a single-search lookup is not in the library yet). The slot order is the hash order,
not the order keys were added: sort the keys yourself when order matters.

```okayscript run
Map<string_view, int> counts = Map<string_view, int>()
string_view text = "the cat and the dog and the bird"
unsigned long start = 0
for (unsigned long i = 0; i <= text.length; i++) {
    if (i == text.length || text[i] == 32) {
        string_view w = text[start..i]
        if (counts.Has(w)) {
            counts[w] += 1
        } else {
            counts.Set(w, 1)
        }
        start = i + 1
    }
}
print(counts.Length())
print(counts["the"])
print(counts.Get("and"))
print(counts.Remove("cat"))
print(counts.Has("cat"))
int total = 0
for (unsigned long s = 0; s < counts.Slots(); s++) {
    if (counts.Filled(s)) {
        total += counts.ValueAt(s)
    }
}
print(total)
```

```output
5
3
2
true
false
7
```

```okayscript panic
Map<string_view, int> m = Map<string_view, int>()
m["missing"] = 1
```

```text
panic: the Map has no such key
  at okay.collections.Map<string_view,int>.At (okay/collections.okay:348:13)
  at main (main.okay:2:2)
```

## Map keys and hashing

**Status: Implemented.**

A key type must be one of: a whole number, `bool`, `char`, a plain enum, `string_view`, or a struct with two methods,
`function Hash(this) -> unsigned long` and `function Equals(this, T other) -> bool`. `string` has both, so `Map<string, V>` works. A struct key without
them is refused at the `Map` use (OS2010, "P has no method `Hash`").

The intrinsics behind this are usable directly: `Hash(x)` gives an `unsigned long` (`HashU64` for whole numbers, bools, chars and
plain enums; `HashStr` for `string_view`s; `x.Hash()` for a struct), and `Equal(a, b)` compares (`a == b`, or `a.Equals(b)`).
`HashU64` mixes the bits with shifts, xors and two multiplications by an odd constant (every step can be undone, so
two different numbers never give the same hash); `HashStr` folds the bytes in one at a time and then mixes. These are
fast, not cryptographic: do not use them for security.

```okayscript run
struct Cell {
    int x
    int y

    function Hash(this) -> unsigned long {
        return HashU64(((x as unsigned long) << 32) ^ (y as unsigned long & 4294967295))
    }
    function Equals(this, Cell o) -> bool {
        return x == o.x && y == o.y
    }
}

Map<Cell, string_view> board = Map<Cell, string_view>()
board.Set(Cell { x = 1, y = 2 }, "rook")
board.Set(Cell { x = -3, y = 0 }, "king")
print(board.Get(Cell { x = 1, y = 2 }))
print(board.Has(Cell { x = 2, y = 1 }))
Map<string, long> ages = Map<string, long>()
ages.Set(string("ann"), 31)
print(ages.Get(string("ann")))
print(Hash(42) == HashU64(42))
```

```output
rook
false
31
true
```

**A `string_view` key that comes from a `string`** points into that `string`'s bytes. If the `string` changes or ends while the
key is in the Map, the key reads freed memory; the compiler does not catch this yet (see
[Memory Management](Memory-Management#what-is-not-checked-yet)). Use `string_view` keys for literals and for text that
outlives the Map, and `string` keys otherwise.

## string

**Status: Implemented.**

`string` (from `okay.text`) is UTF-8 text that owns its bytes on the heap and can grow. Make one
with `string("text")`; `AsStr()` gives a `string_view` view of it. The full list of methods (`Append`, `Push`, `AppendI64`,
`AppendF64`, `Slice`, `ParseI64`, `ParseF64` and more) is on the
[Standard Library Reference](Standard-Library-Reference#okaytext-prelude).

```okayscript run
string s = string("total: ")
s.AppendI64(42)
s.Push(' ')
s.Append("points")
print(s.AsStr())
print(s.Length())
print(s.Slice(0, 5))
print(s.Equals(string("total: 42 points")))
```

```output
total: 42 points
16
total
true
```

## Collections of values that need cleanup

**Status: Implemented.**

Every collection cleans up what it holds: a `List<string>` frees each `string`, then its own buffer; `Map.Set` cleans up
a value it replaces; `Map.Remove` cleans up the key and value. Putting a value in moves it (the old variable can no
longer be read); taking one out is `Pop`, `RemoveAt` or `Box.Take`. `LiveBlocks()` counts the heap blocks still in
use, which is how the tests check that nothing leaks:

```okayscript run
function Work() {
    Map<int, List<string>> groups = Map<int, List<string>>()
    for (int i = 0; i < 20; i++) {
        string name = string("item")
        name.AppendI64(i as long)
        if (!groups.Has(i % 3)) {
            groups.Set(i % 3, List<string>())
        }
        groups.At(i % 3).Push(name)
    }
    print(groups.Get(0).Length())
    print(groups.Get(2)[1].AsStr())
    groups.Set(0, List<string>())     // the old list and its 7 Strings are cleaned up
    print(groups.Get(0).Length())
}

Work()
print(LiveBlocks())
```

```output
7
item5
0
0
```

## Queries

**Status: Implemented** (round E6, design note 70) for the source and steps below, written where they are walked.

A query takes a source and some steps, and ends in a result, or is walked by `foreach`. It is compiled into the one
loop a person writes by hand: the source's own loop, each lambda's expression in place, and the result built in a
hidden variable. Nothing is stored between the steps, nothing is called through a function value, and nothing is
allocated until a step that makes a List, a Map or a string (`tests/same_code/queries.okay` shows the code is the same
as the hand-written loop).

Sources: a `List`, an array, a slice, a `Map` (a key and a value), a `string_view` or `string` (its characters), a range
`(a..b)`, `Iterate(start, step)` (start, step(start), ...; it never ends, so take `First(n)`), and any struct with
`Next() -> T?` (`text.Split(s, ",")`).

| Step | What it gives |
|---|---|
| `Keep(f)` | the items for which `f(x)` is true |
| `Convert(f)` | `f(x)` for each item |
| `Indexed()` | each item with its number (0, 1, ...): two values |
| `First(n)`, `After(n)` | the first n items; the items after the first n |
| `Reversed()` | a List's, array's or slice's items from the end (first in the query) |
| `Paired(other)` | each item with the item of `other` (a List, array, slice or walk) at the same place: two values; stops at the shorter |
| `Total()`, `Total(f)` | the sum (of `f(x)`) |
| `Combine(start, f)` | `f(...f(f(start, x0), x1)..., xn)` |
| `CountOf()`, `CountOf(f)` | how many items (for which `f(x)` is true), an `unsigned long` |
| `Any(f)`, `All(f)` | whether some item / every item passes; stop at the first that decides |
| `FindFirst(f)` | the first item that passes, or None (`T?`) |
| `IndexOf(v)` | the number of the first item equal to v, or None |
| `Smallest()`, `Largest()`, `SmallestBy(key)`, `LargestBy(key)` | the item (by its key), or None when there is none |
| `ToList()`, `Sorted()`, `SortedBy(key)`, `Unique()` | a new List of the items (sorted; by key; each value once, first kept) |
| `Grouped(key)` | a `Map<K, List<T>>` of the items by key |
| `Joined(sep)` | the items' text with `sep` between them, a `string` |

A lambda in a query is one expression (OS2164); it may read the variables around it. Over two values (a Map's key and
value, `Indexed`, `Paired`) a lambda takes two parameters, or one, which is a [tuple](Language-Reference#tuples).
A query view is walked where it is written: `var v = xs.Keep(..)` is OS2165 (end it with a result, or walk it with
`foreach`). Items that own something (a `string`) are copied into a result with their `Copy()`.

```okayscript run
struct Unit {
    string_view name
    int hp
    int team
}

Unit[4] units = [Unit { name = "ann", hp = 3, team = 1 }, Unit { name = "bob", hp = 0, team = 1 },
                 Unit { name = "cy", hp = 7, team = 2 }, Unit { name = "di", hp = 5, team = 2 }]
print(units.CountOf((u) => u.hp > 0))
print(units.Keep((u) => u.team == 2).Total((u) => u.hp))
print((units.LargestBy((u) => u.hp) ?? units[0]).name)
print(units.SortedBy((u) => u.hp).Convert((u) => u.name).ToList())
foreach (i, u in units.Keep((u) => u.hp > 0).Indexed()) {
    print($"{i}: {u.name}")
}
print((0..5).Convert((i) => i * i).Total())
print(Iterate(1 as long, (x) => x * 3).First(4).ToList())
Map<string_view, int> stock = Map<string_view, int>()
stock.Set("apple", 3)
stock.Set("fig", 12)
print(stock.Total((k, v) => v))
print("a,bb,ccc".Split(",").Convert((p) => p.Length()).Joined("+"))
```

```output
3
12
cy
[bob, ann, di, cy]
0: ann
1: cy
2: di
30
[1, 3, 9, 27]
15
1+2+3
```

```okayscript error=OS2165
List<long> xs = List<long>()
var big = xs.Keep((x) => x > 3)
```

```text
main.okay:2:14: error OS2165: a query view is walked where it is written: walk it with `foreach (x in ..)`, or end it with a result such as `.ToList()`, `.Total()` or `.CountOf()`
    var big = xs.Keep((x) => x > 3)
                 ^
```

## Which one to use

| Need | Use |
|---|---|
| a small, fixed number of values (a vector, a 4x4 matrix, a board) | `T[N]` |
| a function that takes "some elements of an array" | a `T[]` parameter |
| a sequence that grows, or whose length is known only at run time | `List<T>` |
| look up by a key | `Map<K, V>` |
| text that is built or changed | `string`; pass it on as `string_view` with `AsStr()` |
| one value on the heap, or a recursive type | `Box<T>` ([Memory Management](Memory-Management#box)) |
| objects that several owners share | a `class` and `List<C>` ([Structures and Objects](Structures-and-Objects#classes)) |
| data shared between threads | `sync.Mutex<List<T>>`, `sync.Channel<T>`, `sync.Shared<T>` ([Multithreading and Async](Multithreading-and-Async)) |

## Not done yet

- A query view kept in a variable or passed to a function (OS2165), and a lambda of more than one expression in a
  query (OS2164).
- A slice in a class object (OS2161).
- A Map lookup that searches once and gives "the value or nothing" (today: `Has`, then `Get`).
- Arrays over 1 MiB, growable byte buffers other than `List<unsigned char>` (design note 23.2 row 23).
- `==` on arrays (OS2012).
- Allocators as a type parameter of the collections (design note 3.3).
- `Set<T>`, double-ended queues and other collections: not in the library.

## Sources

- Standard library: `okayscript/okay/collections.okay` (List, Map, hashing, sorting), `okayscript/okay/text.okay`
  (`string`), `okayscript/okay/mem.okay` (Box).
- Compiler: `okayscript/native/src/Check.cpp` (arrays, slices, ranges, `foreach`, index operators, queries:
  `QueryValue`, `QueryLoop`).
- Design: `docs/scripting/okayscript_systems_design.md` sections 16 (arrays and bounds), 19 (`string_view`), 22 (List, Map,
  `string`), 29 (`SortBy`, index operators), 70 (round E6: foreach over List and Map, ranges, queries, slices as fields
  and results).
- Tests: `okayscript/native/tests/run/` `array_*`, `slice_*`, `foreach_forms`, `str_*`, `list_basic`, `map_basic`,
  `string_basic`, `sorting`, `foreach_collections`, `ranges`, `queries`, `slice_views`; `tests/panic/` `index_*`,
  `range_*`, `list_*`, `map_missing_key`, `query_lambda_panic`, `reversed_shrink`.
