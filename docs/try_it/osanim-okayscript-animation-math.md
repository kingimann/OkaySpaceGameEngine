---
id: osanim
row: | osanim | The animation math with no scene (keyframe curves, the built-in humanoid's walk, run, crouch, crawl, gestures) in OkayScript | `set OKAY_OKAYSCRIPT_ANIMATION=1`, then `OkayEngine.exe`; Console line `[anim] animation math: OkayScript ...`; New Project > Third Person, Play: W, Shift+W, Ctrl, Space: everything as before | Same results as the C++ on random inputs when both use the same sin/cos (Linux, and the Windows code through our stand-ins), within 0.05 degrees with the C library's; off by default (slower per call); nothing run on Windows |
---
## osanim. The animation math in OkayScript (switch it on to try it)

**What it is.** Two parts of the engine's animation code that need no scene are now also written in OkayScript
(`okayscript/engine/animation/animation.okay`): the keyframe curves every animation clip is made of (finding a time's
keys, the smooth or straight curve between them, and dropping keys a straight line already gives), and the built-in
humanoid's own motion (the walk and run strides, the crouch walk and the prone crawl, idle, jump, fall, hang, the gestures
and emotions, the landing's knee bend, kneeling). The release has both versions. It runs the C++ one unless you ask for the
OkayScript one, because the OkayScript one is still slower per call (rule 2b; numbers in
`docs/status/okayscript_migration.md`, row "Animation"). Nothing should look different with either.

**Steps (Windows release).**
1. Open a Command Prompt in the install folder (the one with `OkayEngine.exe`).
2. `set OKAY_OKAYSCRIPT_ANIMATION=1`, then `OkayEngine.exe`.
3. Open the Console. Expected line: `[anim] animation math: OkayScript (okayscript/engine/animation/animation.okay)`.
   Without the variable it says `[anim] animation math: C++ (OKAY_OKAYSCRIPT_ANIMATION=1 runs the OkayScript version)`.
4. In the launcher make a new project from the **Third Person** template (as in 7r) and press **Play**. Hold **W** (a
   walk), **Shift+W** (a run), hold **Ctrl** (crouch; add W for the crouch walk), **Space** (jump and land), and stand still
   (idle breathing, now and then a glance to the side). Everything must look as it does without the variable.
5. Open `examples\player\player_feel_lab.okayscene` and **Play**: walk and run over the course; same as before.
6. The player: in the same Command Prompt, `Tools\OkaySpacePlayer.exe examples\player\player_feel_lab.okayscene`. The file
   `player.log` (or the console) has the same `[anim] animation math: OkayScript ...` line.
7. `set OKAY_OKAYSCRIPT_ANIMATION=` to go back to the default (C++).

**What you should see.** The same motion as before; only the log line changes. The OkayScript sine and cosine are its own
(correctly rounded), so an angle can differ from the C++ one in its last digits, far below anything visible (at most a few
thousandths of a degree in the tests). If a pose looks different, please say which state: that is a bug in the OkayScript
version.

**Status.** Checked on Linux: the comparison test (`tests/okayscript_compare/interop/animation_compare.cpp`) gives the
same values as the C++ on about 1.4 million random cases when the C++ is given OkayScript's sin, cos, atan2, acos and pow,
on linux-x64 and on the windows-x64 code through our stand-ins; the engine's own test (`test_okayscript_systems`) checks
the engine build with the C library within a bound. Unverified: a real Windows run (steps 2 to 6). Builds for other systems
than Linux and Windows (MSVC, macOS, the web) have only the C++ version.
