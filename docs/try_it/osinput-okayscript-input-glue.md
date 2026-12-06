---
id: osinput
row: | osinput | The engine's input glue (keys, mouse buttons, touch controls, use and lean keys, tap-or-hold) in OkayScript | `set OKAY_OKAYSCRIPT_INPUT=1`, then `OkayEngine.exe`; Console line `[input] input glue: OkayScript ...`; Play `examples\input\input_playground.okayscene` and `examples\fp_hand\fp_hand_test.okayscene`: everything as before | Same results as the C++ on random inputs (Linux, and the Windows code through our stand-ins); off by default (slower per call); nothing run on Windows |
---
## osinput. The engine's input glue in OkayScript (switch it on to try it)

**What it is.** The engine's own input code (`engine/src/Input`, `engine/include/okay/Input`: which key a letter is on, the
chars a key press gives the game, the mouse buttons, the on-screen joystick, pad and buttons, when a world click or a key is
blocked, the shared Interact (E) key, who owns a pickup, drop or lean key, and "tap or hold") is now also written in
OkayScript (`okayscript/engine/input/input.okay`). The release has both versions. It runs the C++ one unless you ask for the
OkayScript one, because the OkayScript one is still slower per call (rule 2b; numbers in
`docs/status/okayscript_migration.md`, row "Input"). Nothing should look or feel different with either.

**Steps (Windows release).**
1. Open a Command Prompt in the install folder (the one with `OkayEngine.exe`).
2. `set OKAY_OKAYSCRIPT_INPUT=1`, then `OkayEngine.exe`.
3. Open the Console. Expected line: `[input] input glue: OkayScript (okayscript/engine/input/input.okay)`. Without the
   variable it says `[input] input glue: C++ (OKAY_OKAYSCRIPT_INPUT=1 runs the OkayScript version)`.
4. **File > Open** `examples\input\input_playground.okayscene`, **Play**. Press letters, digits, the arrows, Shift, Ctrl,
   F1-F12, the numpad and Tab; click with all mouse buttons, the side buttons too. Station A must show the same keys and
   buttons as without the variable.
5. Stop. Open `examples\fp_hand\fp_hand_test.okayscene`, **Play**: walk to an item and press **E** to pick it up and
   again to drop it; press **Q** to lean. E must pick up and drop and not also lean or open a bag, as before.
6. The player: in the same Command Prompt, `Tools\OkaySpacePlayer.exe examples\input\input_playground.okayscene`. The
   file `player.log` (or the console) has the same `[input] input glue: OkayScript ...` line.
7. `set OKAY_OKAYSCRIPT_INPUT=` to go back to the default (C++).

**What you should see.** Everything behaves exactly as before; only the log line changes. If something differs, please say
what you pressed: that is a bug in the OkayScript version.

**Status.** Checked on Linux: the comparison test (`tests/okayscript_compare/interop/input_compare.cpp`) gives the same
results as the C++ on about 2.2 million random cases, frame by frame for touch controls and tap-or-hold, with the
callbacks asked the same questions in the same order, on linux-x64 and on the windows-x64 code through our stand-ins; the
engine's input tests run here (`test_input_deep`, `test_input_keyboard_mouse`, `test_touch_controls`,
`test_ui_input_guard`, `test_okayscript_systems`) pass with either version. Unverified: a real Windows run (steps 2 to 6), a real touch screen, a real
controller. Builds for other systems than Linux and Windows (MSVC, macOS, the web) have only the C++ version.
