---
id: okayscript-lang-gaps-3
row: | okayscript-lang-gaps-3 | OkayScript language: read-only slices `const T[]` (constant arrays passed to functions), lambdas in generics with an interface constraint link, `ref` one field beside another, `IsNull` on C function pointers, `OrderedMap`/`OrderedSet`/`PriorityQueue`, two `okayscript fmt` fixes | `Tools\okayscript.exe run examples\okayscript_native\language_gaps_3.okay` | New on `claude2/okayscript-lang-gaps-3`, not merged or released; tested on Linux (linux-x64, linux-arm64 in our simulator, windows-x64 through stand-ins); a real Windows PC unverified |
---
## okayscript-lang-gaps-3. OkayScript: six more language gaps closed (branch `claude2/okayscript-lang-gaps-3`, not merged or released yet)

Compiled OkayScript programs (`okayscript run` and `okayscript build`) gain six things the engine ports needed
(design note 83 in `docs/scripting/okayscript_systems_design.md`). Game scripts in the editor are not changed.

1. **Read-only slices.** A parameter `const int[] xs` takes a constant array (`const int[] kCosts = [..]`), a part of
   one (`kCosts[1..3]`), or any array. Its items can be read, not changed. Constant arrays now sit in the program's
   read-only data.
2. **A lambda inside a generic function with an interface constraint** (`function F<S: Scorer>(..)`) that is given to
   another function no longer fails to link ("missing symbol ...lambda").
3. **`F(ref bits, data)` in a method:** one field can be lent to be changed while another field is read in the same
   call. The same field twice is still an error.
4. **`callback.IsNull()`** tells whether a C function pointer is empty.
5. **`OrderedMap`, `OrderedSet` and `PriorityQueue`** in okay.collections: a map and a set kept sorted (a walk gives
   the keys in order) and a queue that gives the smallest item first.
6. **`okayscript fmt`** keeps `if (c) (x >> 1) ^ m else x` as written and indents the body of `for i in 0..n` on the
   next line.

**Steps (Windows, release or test build from the first release after this is merged; the program ships in the
`examples` folder).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_native\language_gaps_3.okay`.

**What you should see.** Exactly the 10 lines of `examples\okayscript_native\language_gaps_3.expected.txt`: `22`
(all of the constant array through a read-only slice), `11` (a part of it), `6` (the lambda in the constrained
generic), `31` (the field lent beside another), `true` (an empty C function pointer), then `apple`, `fig`, `pear` (the
OrderedMap's keys in order, though added as pear, apple, fig), then `2` and `4` (the two smallest costs from the
PriorityQueue).

**To see the new checks**, write a file `bad.okay`:

```
function Clear(const int[] xs) {
    xs[0] = 0
}
```

then run `Tools\okayscript.exe check bad.okay`: error OS2022, "`xs` is a const int[], a read-only view: its items
cannot be changed through it".

**What was verified.** On Linux: the example on linux-x64 and as Windows code through our kernel32 stand-ins (debug
and `--release`); the compiler's test programs on all three targets (linux-arm64 in our simulator); the formatter on
every `.okay` file of the library and tests (same compiled code before and after). Running `okayscript.exe` on a real
Windows PC is unverified.

Guides: [Data Types and Variables](../wiki/okayscript/Data-Types-and-Variables.md#read-only-slices-const-t),
[Functions and Control Flow](../wiki/okayscript/Functions-and-Control-Flow.md),
[Native Library Interoperability](../wiki/okayscript/Native-Library-Interoperability.md#c-function-pointers-and-callbacks),
[Standard Library Reference](../wiki/okayscript/Standard-Library-Reference.md#okaycollections-prelude).
