---
id: okayscript-lang-gaps-2
row: | okayscript-lang-gaps-2 | OkayScript language: `for i in 0..Lib.COUNT {` reads right, `~x` (bitwise not), constant arrays `const int[] K = [..]`, `math.RoundEven`, `math.MinOrFirst`/`MaxOrFirst` (C++'s std::min/max) | `Tools\okayscript.exe run examples\okayscript_native\language_gaps.okay` | New on `claude2/okayscript-lang-gaps-2`, not merged or released; tested on Linux (linux-x64, linux-arm64 in our simulator, windows-x64 through stand-ins); a real Windows PC unverified |
---
## okayscript-lang-gaps-2. OkayScript: five language gaps closed (branch `claude2/okayscript-lang-gaps-2`, not merged or released yet)

Compiled OkayScript programs (`okayscript run` and `okayscript build`) gain five things the engine ports needed
(design note 82 in `docs/scripting/okayscript_systems_design.md`). Game scripts in the editor are not changed.

1. **A loop up to another module's constant.** `for i in 0..fx.LINES {` used to fail: the compiler read
   `fx.LINES { ... }` as a struct literal. Now, in the head of `for i in a..b`, a `{` starts the loop's body. A struct
   literal there goes in parentheses, `for i in 0..(Span { n = 4 }).n {`, and the error says so when they are missing.
2. **`~x`** turns every bit of a whole number around, in its own type (`~` of the `unsigned char` 15 is 240).
3. **Constant arrays**: `const int[] kTable = [3, 1, 4]` at the top of a file. Read them like any array; changing one
   is an error (OS2022) that says to copy it first.
4. **`math.RoundEven(x)`** rounds halves to the even whole number (0.5 to 0, 1.5 and 2.5 to 2), the IEEE 754 rule and
   C's `nearbyint`. `math.Round` still rounds halves away from zero.
5. **`math.MinOrFirst(a, b)` and `math.MaxOrFirst(a, b)`** give exactly C++'s `std::min`/`std::max`: the first argument
   when neither is smaller (a NaN, or 0.0 and -0.0). `math.Min`/`math.Max` are unchanged.

**Steps (Windows, release or test build from the first release after this is merged; the program ships in the
`examples` folder).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_native\language_gaps.okay`.

**What you should see.** Exactly the 15 lines of `examples\okayscript_native\language_gaps.expected.txt`: `red`,
`green`, `blue` (the loop up to `Color.Count`), then `6`, `5`, `3` (7 with each mask's bit cleared by `& ~m`), `240`
(`~` of 15), then `0.0`, `2.0`, `2.0`, `-2.0` (RoundEven of 0.5, 1.5, 2.5, -2.5) and `3.0` (Round of 2.5), then `nan`
(MinOrFirst(NaN, 1)), `1.0` (MinOrFirst(1, NaN)) and `1.0` (Min(NaN, 1)).

**To see the new checks**, write a file `bad.okay` with the two lines `const int[] kTable = [1, 2, 3]` and
`kTable[0] = 9`, then run `Tools\okayscript.exe check bad.okay`: error OS2022, "`kTable` is a constant array: its items
cannot be changed (copy it into a variable to change the copy: `var t = kTable`)". A line `print(~1.5)` gives OS2012,
"`~` needs a whole number, found double".

**What was verified.** On Linux: the example on linux-x64 and as Windows code through our kernel32 stand-ins (debug and
`--release`); the compiler's test programs on all three targets (linux-arm64 in our simulator); `math.RoundEven`,
`MinOrFirst` and `MaxOrFirst` against the C library (`nearbyint`, `std::min`, `std::max`) on 1,000,000 inputs each,
bit for bit. Running `okayscript.exe` on a real Windows PC is unverified.

Guides: [Language Reference](../wiki/okayscript/Language-Reference.md#operators-and-precedence),
[Data Types and Variables](../wiki/okayscript/Data-Types-and-Variables.md#constant-arrays),
[Standard Library Reference](../wiki/okayscript/Standard-Library-Reference.md) (okay.math).
