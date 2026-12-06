---
id: okayscript-lang-gaps-4
row: | okayscript-lang-gaps-4 | OkayScript: a local read-only slice `const int[] x = ..` in a function; the CRC and AI ports use constant arrays, `~` and the library's PriorityQueue | `Tools\okayscript.exe run examples\okayscript_native\language_gaps_4.okay` | New on `claude2/okayscript-lang-gaps-4`, not merged or released; tested on Linux (linux-x64, linux-arm64 in our simulator, windows-x64 through stand-ins); a real Windows PC unverified |
---
## okayscript-lang-gaps-4. OkayScript: local read-only slices, and the ports use the new features (branch `claude2/okayscript-lang-gaps-4`, not merged or released yet)

Compiled OkayScript programs can now write `const int[] x = value` inside a function: a read-only view of a table,
set once (design note 84 in `docs/scripting/okayscript_systems_design.md`). Before, this was error OS2011. The CRC-32
port and the AI path ports now use constant arrays, `~` and the library's `PriorityQueue`; what they compute is
unchanged (the comparison tests with the C++ still find 0 differences). Game scripts in the editor are not changed.

**Steps (Windows, release or test build from the first release after this is merged; the program ships in the
`examples` folder).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_native\language_gaps_4.okay`.
3. For the ports: run the AI demo as its own try-it entry says (`examples\okayscript_ai\path_demo.okay`); it prints the
   same as before.

**What you should see.** Exactly the 3 lines of `examples\okayscript_native\language_gaps_4.expected.txt`: `3` (the
last three scores, a local `const int[]`), `30` (the best of them) and `1.0` (the local weights added up).

**To see the new check**, add a line `lastThree = kScores` after `const int[] lastThree = kScores[2..]` and run
`Tools\okayscript.exe check` on the file: error OS2006, "`lastThree` is a `const` local: it is set once, where it is
declared".

**What was verified.** On Linux: the example on linux-x64 and as Windows code through our kernel32 stand-ins (debug and
`--release`); the compiler's test programs on all three targets; the CRC, grid path, navmesh and inflate comparisons
with the C++ on linux-x64, the Windows stand-ins and as a shared library, 0 differences. Running on a real Windows PC is
unverified.

Guides: [Data Types and Variables](../wiki/okayscript/Data-Types-and-Variables.md#read-only-slices-const-t).
