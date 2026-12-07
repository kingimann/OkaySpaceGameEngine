---
id: oscore2
row: | oscore2 | The engine's JSON reader and writer, its tolerant float reader, its command-line parser and its countdown and cooldown timers written in OkayScript (ports; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_core\config_demo.okay`, then `timers_demo.okay` | New on `claude2/okayscript-port-core-2`, not merged or released; tested on Linux (Windows code through stand-ins; real Windows run pending); the comparison with the C++ cannot be run from a release |
---
## oscore2. OkayScript ports of the JSON reader and writer, tolerant floats, the command line and the timers (comparative, not switched on)

**What it is.** More of the engine's "Core" written again in OkayScript, beside the C++: the JSON reader and writer
the engine uses for settings and data files, the forgiving float reader (it also accepts `nan` and `inf`), and the
command-line parser the player and tools use (`--windowed`, `--width 1280`, `--cvar NAME=VALUE`, the usage text). The
engine still runs the C++ copies. Test programs run both copies on the same inputs, including every JSON file in the
repository, and show they give the same answers. Tracker row: "Core" in `docs/status/okayscript_migration.md`;
design notes 87 and 88 in `docs/scripting/okayscript_systems_design.md`.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_core\config_demo.okay`.
   It compiles the demo (with the port files the release puts in `examples\okayscript_core\engine\core`) and runs it.

**What you should see.** Exactly the lines in `examples\okayscript_core\config_demo.out`: `read 5 keys; size has 2
numbers`, then the settings written back indented (`"name": "Okay é"`, `"volume": 0.8`, `"size"` with `1280` and
`720`, `"big": 1e+21`, `"tiny": 5e-324`); four broken documents with their messages (`leading zero at byte 7`,
`bad number at byte 6`, `lone high surrogate at byte 7`, `expected ':' at byte 5`); six floats (`' 1.5 ' -> 1.5`,
`'-inf' -> -inf`, `'NaN(1)' -> nan`, `'1e' -> not one number`, `'3.4e39' -> not one number`, `'0.1' -> 0.1`); the
line `windowed true, width 1280, cvars 2, scene level1.okayscene`; and the usage text starting
`Usage: OkaySpacePlayer [options]`.

3. Run `Tools\okayscript.exe run examples\okayscript_core\timers_demo.okay` (the countdown and cooldown timers a game
   polls each frame).

**What you should see.** Exactly `examples\okayscript_core\timers_demo.out`: `fuse: went off on frame 180` (a
3-second fuse at 60 frames a second, once), the jump buffer lines (`jumps true; again false`, then `jumps false`),
`held fire at 30 fps for 10 s: 40 shots` and the same 40 at 60 and 144 fps, `a day-long countdown after one hour of
frames: 82800 s left`, `a countdown of -5 s: duration 0.0, goes off on the next tick: true`, and
`saved and loaded: remaining 1.5, paused true, running false`.

**The C++ fix in this change.** A number option with a NUL byte inside (`--width 5<NUL>x`) used to be read as `5`;
now it is refused. Nothing typed at a prompt can contain a NUL, so this is not visible by hand;
`tests/test_command_line_strict.cpp` checks it.

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so a release cannot run it. On Linux:
`okayscript/native/build.sh`, then
`OKAY_INTEROP_NAMES="json_compare tolerant_numbers_compare command_line_compare countdown_compare" bash okayscript/native/tests/run_interop.sh okayscript/native/build/okayscript`.
Every line must end in `0 differ` and the last line must say `identical`. In GitHub's `okaycodegen-run` workflow the
"Windows" job runs the same programs on a real Windows machine.

**Status.** Verified here on Linux: the demo (debug, `--release`, and as Windows code through our stand-ins) and the
four comparisons (about 1.1 million inputs: 0 differences). Unverified until the CI run is read: a real Windows and
a real linux-arm64 run. Not done: the engine does not use these copies.
