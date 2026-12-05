# Arrays and Collections

OkayScript has three built-in ways to hold many values of one type, and three standard-library collections. A
**fixed array** `T[N]` holds exactly N values inline (no heap). A **slice** `T[]` is a view of part of an array, used to
pass arrays of any length to a function. A **`string_view`** is read-only UTF-8 text that can be indexed by byte. On the heap,
`List<T>` is a growable array, `Map<K, V>` a hash table, and `string` growable text. This page covers each one: how
to make it, read it, change it and walk it, what is checked, what panics, and what the compiler refuses.

All of it is **Implemented** on linux-x64, linux-arm64 and windows-x64, for module files (compiled with
`okayscript build`). `List`, `Map`, `string` and `Box` are part of the prelude: no `import` is needed.

## Contents

- [Fixed arrays: T\[N\]](#fixed-arrays-tn)
- [Slices: T\[\]](#slices-t)
- [Ranges](#ranges)
- [foreach](#foreach)
- [string_view as bytes and characters](#string_view-as-bytes-and-characters)
- [List](#list)
- [Sorting](#sorting)
- [Map](#map)
- [Map keys and hashing](#map-keys-and-hashing)
- [string](#string)
- [Collections of values that need cleanup](#collections-of-values-that-need-cleanup)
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
module main

const N = 5

function main() {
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
}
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
module main

function main() {
    int[3] a = [1, 2, 3]
    int i = 5
    print(a[i])
}
```

```text
panic: index out of bounds (index 5, length 3)
  at main (main.okay:6:12)
```

## Slices: T[]

**Status: Implemented** (as parameters and locals; slices in struct fields and as results are not).

A slice `int[]` is a view: a pointer to the first element it sees and a length. It does not own the elements;
changing an element through a slice changes the array it looks at. An array goes wherever a slice is wanted, so one
function can take arrays of every length.

- `s.length` is the number of elements; `s[i]` is checked like an array index.
- A slice of a slice is another view of the same array.
- A slice **cannot be stored in a struct field** or **returned** (OS2011): it would outlive what it looks at. It can be
  a parameter or a local variable.
- An array literal can be given where a slice is wanted (`Sum([1, 2, 3])`).

```okayscript run
module main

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

function main() {
    int[6] a
    Fill(a, 10)             // a is 10 11 12 13 14 15
    print(Sum(a))
    int[] mid = a[1..4]     // 11 12 13
    print(mid.length)
    print(Sum(mid))
    mid[0] = 0              // changes a[1]
    print(a[1])
    print(Sum([4, 5, 6]))
}
```

```output
75
3
36
0
15
```

```okayscript error=OS2011
module main

function Middle(int[] s) -> int[] {
    return s[1..2]
}

function main() {
    int[3] a = [1, 2, 3]
    print(Middle(a).length)
}
```

```text
main.okay:3:29: error OS2011: returning a slice is not in the language yet (stage 5: borrows)
    function Middle(int[] s) -> int[] {
                                ^
```

## Ranges

**Status: Implemented.**

`a[from..to]` is the slice from index `from` up to, not including, `to`. Either end may be left out: `a[..2]` (from
the start), `a[4..]` (to the end), `a[..]` (all). Ranges work on arrays, slices and `string_view`s (a range of a `string_view` gives a
`string_view`). An empty range (`a[3..3]`) is allowed.

- A range that runs backwards or past the end is a panic (`slice range out of bounds (range 4..2, length 6)`); with
  constant ends it is refused while compiling (OS2023).
- A range of a `string_view` must start and end on whole UTF-8 characters, or it panics (`string slice not on a character
  boundary`).

```okayscript run
module main

function Sum(int[] s) -> int {
    int t = 0
    foreach (x in s) {
        t += x
    }
    return t
}

function main() {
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
}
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

**Status: Implemented** for arrays, slices, `string_view`s and `dynamic` lists and maps; **not** for `List` or `Map`.

`foreach (v in xs) { ... }` walks an array, a slice, a `string_view` or a `dynamic` list or map (a map gives its values in the order the keys were added; [dynamic](Data-Types-and-Variables#dynamic-values-whose-kind-is-known-while-running)). `foreach (i, v in xs)` also names the index (an `unsigned long`).
`var` may be written before the names. The names are read-only (OS2006), and the collection is lent for the whole
body. `break` and `continue` work as in other loops.

`foreach` over a `List` or a `Map` is refused (OS2012): use an index loop for a List (`for (unsigned long i = 0; i <
list.Length(); i++)`) and the slot loop for a Map ([below](#map)).

```okayscript run
module main

function main() {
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

```okayscript error=OS2012
module main

function main() {
    List<int> l = List<int>()
    foreach (x in l) {
        print(x)
    }
}
```

```text
main.okay:5:19: error OS2012: `foreach` needs an array, a slice, a string_view or a dynamic, found List<int>
        foreach (x in l) {
                      ^
```

## string_view as bytes and characters

**Status: Implemented.**

A `string_view` is read-only UTF-8 text: a pointer and a length in bytes. `s.length` (or `s.Length()`) is the number of
**bytes**; `s[i]` is the byte at `i` (an `unsigned char`); `foreach (c in s)` walks the **characters** (`char` values, decoded
from UTF-8). A `string_view` cannot be changed (OS2019). See [Data Types and Variables](Data-Types-and-Variables) for `char`
and string literals, and [`okay.text`](Standard-Library-Reference#okaytext-prelude) for `string`.

```okayscript run
module main

function main() {
    string_view s = "héllo"
    print(s.length)
    print(s[0])
    print(s[1])
    int chars = 0
    foreach (c in s) {
        chars++
    }
    print(chars)
    print(s.find("ll"))
    print(s.startsWith("hé"))
}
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
| `function SortBy(ref this, (T, T) => bool before)` | in the order a function gives | whatever the function panics with |

`Get`, `At` and the index give a place, not a copy (a `ref` result): `list.At(i).hp -= 5` changes the item, and the
place is good only inside that statement. An item that needs cleanup cannot be copied out of a List (OS2058): take it
out with `Pop` or `RemoveAt`, or use it in place.

```okayscript run
module main

function main() {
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
}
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
module main

function main() {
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
}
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
module main

function main() {
    List<string> l = List<string>()
    string s = l.Pop()
}
```

```text
panic: Pop on an empty List
  at okay.collections.List<string>.Pop (okay/collections.okay:75:13)
  at main (main.okay:5:18)
```

## Sorting

**Status: Implemented.**

`Sort()` sorts into ascending order by `<`, for types that have it: numbers, chars, and structs with a `Compare` method
([Operators](Structures-and-Objects#operators)). `SortBy(before)` takes a function value or a lambda; `before(a, b)`
is `true` when `a` must come before `b`. Both use introsort (quicksort, with heapsort past a depth limit and insertion
sort for short runs), so every input sorts in O(n log n) time. **The sort is not stable**: items that compare equal may
change their order. Items are only swapped, never copied, so a List of `string`s can be sorted.

```okayscript run
module main

struct Player {
    string_view name
    int score
}

function main() {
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
module main

function main() {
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
}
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
module main

function main() {
    Map<string_view, int> m = Map<string_view, int>()
    m["missing"] = 1
}
```

```text
panic: the Map has no such key
  at okay.collections.Map<string_view,int>.At (okay/collections.okay:348:13)
  at main (main.okay:5:6)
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
module main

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

function main() {
    Map<Cell, string_view> board = Map<Cell, string_view>()
    board.Set(Cell { x = 1, y = 2 }, "rook")
    board.Set(Cell { x = -3, y = 0 }, "king")
    print(board.Get(Cell { x = 1, y = 2 }))
    print(board.Has(Cell { x = 2, y = 1 }))
    Map<string, long> ages = Map<string, long>()
    ages.Set(string("ann"), 31)
    print(ages.Get(string("ann")))
    print(Hash(42) == HashU64(42))
}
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
module main

function main() {
    string s = string("total: ")
    s.AppendI64(42)
    s.Push(' ')
    s.Append("points")
    print(s.AsStr())
    print(s.Length())
    print(s.Slice(0, 5))
    print(s.Equals(string("total: 42 points")))
}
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
module main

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

function main() {
    Work()
    print(LiveBlocks())
}
```

```output
7
item5
0
0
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

- `foreach` over `List` and `Map` (OS2012); use index and slot loops.
- Slices as struct fields or results (OS2011), and a slice view of a `List`'s items.
- A Map lookup that searches once and gives "the value or nothing" (today: `Has`, then `Get`).
- Arrays over 1 MiB, growable byte buffers other than `List<unsigned char>` (design note 23.2 row 23).
- `==` on arrays (OS2012).
- Allocators as a type parameter of the collections (design note 3.3).
- `Set<T>`, double-ended queues and other collections: not in the library.

## Sources

- Standard library: `okayscript/okay/collections.okay` (List, Map, hashing, sorting), `okayscript/okay/text.okay`
  (`string`), `okayscript/okay/mem.okay` (Box).
- Compiler: `okayscript/native/src/Check.cpp` (arrays, slices, ranges, `foreach`, index operators).
- Design: `docs/scripting/okayscript_systems_design.md` sections 16 (arrays and bounds), 19 (`string_view`), 22 (List, Map,
  `string`), 29 (`SortBy`, index operators).
- Tests: `okayscript/native/tests/run/` `array_*`, `slice_*`, `foreach_forms`, `str_*`, `list_basic`, `map_basic`,
  `string_basic`, `sorting`; `tests/panic/` `index_*`, `range_*`, `list_*`, `map_missing_key`.
