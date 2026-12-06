---
id: osanimgraph
row: | osanimgraph | Clip sampling and blending, blend trees, layers and the Animator's transition tests in OkayScript | `set OKAY_OKAYSCRIPT_ANIMATION=1`, then `OkayEngine.exe`; Console line `[anim] animation math: OkayScript ...`; New Project > Third Person, Play: W, Shift+W, Space, Ctrl: the same states and motion as before; an imported model with clips blends as before | Same results as the C++ on about 2.6 million random cases when both use the same sin, cos and acos (Linux, and the Windows code through our stand-ins); within 0.00000015 with the C library's; off by default (slower per call); no animated imported model ships, so the blending part needs your own; nothing run on Windows |
---
## osanimgraph. Clip sampling, blending and the Animator's transitions in OkayScript (switch it on to try it)

**What it is.** More of the engine's animation code that works on plain numbers is now also written in OkayScript (the
"clip graph" part of `okayscript/engine/animation/animation.okay`):

- how a clip is sampled: a rotation key made unit length, the smooth turn between two rotation keys, and dropping rotation
  keys the turn already gives (Reduce);
- the Animator's blend trees: the 2D weights, which two motions a 1D value falls between, and the playback rate of a
  speed-matched tree; an IK weight curve;
- the Animator's transitions: whether the exit time has come and whether a float, int or bool condition holds;
- layers: a layer motion's clip time and phase, how many clips' samples are summed for one bone and how that lands on the
  bone (override at an amount, or added on top for an additive layer);
- the Model Animator's crossfade of two clips, the shared blend phase, and the directional walk/strafe blend (which two
  clips play and how much of each).

It is the same switch as the keyframe curves and the humanoid's motion (try-it `osanim`): one variable turns all of it
on. The release has both versions and runs the C++ one unless you ask, because the OkayScript one is slower per call
(rule 2b; numbers in `docs/status/okayscript_migration.md`, row "Animation").

**Steps (Windows release).**
1. Open a Command Prompt in the install folder (the one with `OkayEngine.exe`).
2. `set OKAY_OKAYSCRIPT_ANIMATION=1`, then `OkayEngine.exe`.
3. Open the Console. Expected line: `[anim] animation math: OkayScript (okayscript/engine/animation/animation.okay)`.
4. In the launcher make a new project from the **Third Person** template and press **Play**. Stand still, then hold **W**
   (walk), **Shift+W** (run), press **Space** (jump, fall, land) and hold **Ctrl** (crouch). The Animator moves between
   its states (Idle, Walk, Run, Jump, Fall, landing) at the same moments as without the variable: those switches are the
   transition tests that now run in OkayScript, and the foot IK weight follows its curve.
5. The blending part (crossfades, blend trees, layers, the walk/strafe blend) runs on a model with its own animation
   clips under a **Model Animator**. No such model ships with the release today, so this step needs your own: import a
   character with clips (for example a Mixamo FBX or glTF with idle, walk and run), give it a Model Animator, press Play
   and move it. It must blend exactly as it does without the variable.
6. `set OKAY_OKAYSCRIPT_ANIMATION=` to go back to the default (C++).

**What you should see.** The same states and the same motion as before; only the log line changes. The OkayScript sine,
cosine and arc cosine are its own (correctly rounded), so a rotation can differ from the C++ one in its last digits (at
most 0.00000015 of a unit quaternion in the tests), far below anything visible. If a transition fires at a different
moment, or a blend looks different, please say which: that is a bug in the OkayScript version.

**Status.** Checked on Linux: the comparison test (`tests/okayscript_compare/interop/clipgraph_compare.cpp`) gives the
same values as the C++ on about 2.6 million random cases when the C++ is given OkayScript's sin, cos and acos, on
linux-x64 (debug and release), as a shared library, and on the windows-x64 code through our stand-ins; the arm64 objects
build and the windows-x64 objects link into a MinGW program (not run). The engine's own test (`test_okayscript_systems`)
checks the engine build with the C library within a bound, and the engine's animation tests pass with the switch on and
off. Unverified: a real Windows run (steps 2 to 5). Not shipped: an animated imported model for step 5.
