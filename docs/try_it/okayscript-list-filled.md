---
id: okayscript-list-filled
row: | okayscript-list-filled | OkayScript: `List<T>().Filled(n, value)`, a list of n copies in one line | `Tools\okayscript.exe run examples\okayscript_native\list_filled.okay` | New on `claude2/okayscript-lang-gaps-5`, not merged or released; tested on Linux (linux-x64, linux-arm64 in our simulator, windows-x64 through stand-ins); a real Windows PC unverified |
---
## okayscript-list-filled. OkayScript: a list of n copies (branch `claude2/okayscript-lang-gaps-5`, not merged or released yet)

Compiled OkayScript programs can make a list of n equal items in one line: `List<int>().Filled(5, 0)` (design note 85
in `docs/scripting/okayscript_systems_design.md`). Each item is its own copy, so changing one changes no other.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_native\list_filled.okay`.

**What you should see.** Exactly the 3 lines of `examples\okayscript_native\list_filled.expected.txt`: `5` (five
scores), `7` (one set to 7, the last still 0) and `0.5` (the second row of a list of lists is untouched when the first
changes).

**What was verified.** On Linux: the example on linux-x64 and as Windows code through our kernel32 stand-ins; the
compiler's test programs on all three targets. A real Windows PC is unverified.

Guides: [Standard Library Reference](../wiki/okayscript/Standard-Library-Reference.md#okaycollections-prelude).
