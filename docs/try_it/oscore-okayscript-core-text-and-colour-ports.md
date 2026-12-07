---
id: oscore
row: | oscore | The engine's small text helpers, safe file-name check, StringId hash and CSS colour reader written in OkayScript (ports; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_core\text_demo.okay` | New on `claude2/okayscript-port-core-1`, not merged or released; tested on Linux (Windows code through stand-ins only); the comparison with the C++ cannot be run from a release |
---
## oscore. OkayScript ports of Core text helpers and the CSS colour reader (comparative, not switched on)

**What it is.** The first pieces of the engine's "Core" written again in OkayScript, beside the C++: the small text
helpers (lower and upper case, trimming, splitting, `key=value` settings lines, escaping text for XML), the check
that a save-file or asset name is safe on every system (no `..`, no drive letters, no `CON` or `NUL`), the StringId
hash the engine uses for names, and the CSS colour reader the in-game browser and the SVG reader use (`#f80`,
`rgb(...)`, `hsl(...)`, `rebeccapurple`). The engine still runs the C++ copies. A test program runs both copies on the
same inputs, including the repository's own files, and shows they give the same answers. Tracker row: "Core" in
`docs/status/okayscript_migration.md`.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_core\text_demo.okay`.
   It compiles the demo (with the two port files the release puts in `examples\okayscript_core\engine\core`) and runs it.

**What you should see.** Exactly the lines in `examples\okayscript_core\text_demo.out`: three settings
(`setting 'volume ' -> ' 0.8' (trimmed: 6 and 3 bytes)`, then `name` and `fullscreen`; the comment line is skipped),
the pieces `red`, `green`, `blue`, the XML line `&lt;a href=&quot;x&quot;&gt;Tom &amp; Jerry&apos;s&lt;/a&gt;`, six
file names with their verdicts (`slot1.sav: ok`, `../secret.sav: contains '..'`, `CON.txt: a reserved device name`,
`saves/slot 2.sav: ok`, `c:boot.sav: contains ':'`, `dots.: a part ends in a dot or a space`),
`StringId of 'PlayerSpawn': #d47391899405cdef`, and seven colours: `#f80` is `255 136 0 255`, `#11223344` is
`17 34 51 68`, `rgb(255 128 0 / 50%)` is `255 128 0 128`, `hsl(120, 100%, 25%)` is `0 128 0 255`, `RebeccaPurple` is
`102 51 153 255`, `transparent` is `0 0 0 0`, and `rgb(1, 2)` is `not a colour`.

**The C++ fix in this change.** A colour with a NUL byte inside a number (`rgb(10<NUL>px, 0, 0)`) used to be read as
`rgb(10, 0, 0)`; now it is not a colour. Nothing a person types can contain a NUL, so this is not visible in the
editor; `tests/test_css_color.cpp` checks it.

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so a release cannot run it. On Linux:
`okayscript/native/build.sh`, then
`OKAY_INTEROP_NAMES="text_util_compare css_color_compare" bash okayscript/native/tests/run_interop.sh okayscript/native/build/okayscript`.
Every line must end in `0 differ` and the last line must say `identical`. With `OKAY_INTEROP_TIMING=1` it also prints
how long both take (and the number of repository inputs) to standard error. In GitHub's `okaycodegen-run` workflow the
"Windows" job runs the same programs on a real Windows machine.

**Status.** Verified here on Linux: the demo (debug, `--release`, and as Windows code through our stand-ins of the
Windows calls) and both comparisons on linux-x64, as a shared library and as Windows code through the stand-ins
(about 120,000 generated text inputs, 175,000 repository inputs, 400,000 colours: 0 differences). Unverified: a real
Windows run of the demo and of the comparison programs. Not done: the engine does not use these copies.
