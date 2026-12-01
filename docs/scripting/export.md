# Scripts in exported games, and the scripting examples

> **What this is:** how an exported game runs its scripts without the editor, and the example scenes (one per language and
> one mixed) that show and test it.
> **Last checked:** 2026-11-30 (branch `claude/okay-api`).

## Scripts in an exported game

A scene file carries each text script's source inside its Script record (`script "<language>" "<source>" "<file>" ...`), so
an exported game's `game.okayscene` runs its `.okay`, `.cs`, `.lua` and `.js` scripts even when the script files are not in
the game folder; the file name is kept for the debugger and the Script Editor. A visual script's record carries the graph's
text too, and the player prefers the `.okayvs` file beside the scene when it is there. The player (`player/main.cpp`) opens
the scene with the engine's loader (`SceneSerializer::LoadFromFile`); no editor code is involved.

Prefabs, sounds and scene parts a script loads at run time must be in the game folder. The export pipeline
(`Core/BuildPipeline`, the other lane) decides what is copied; nothing in this branch changes it.

## The example scenes

`examples/scripting/<okayscript | lua | javascript | csharp | visual | mixed>/`, shipped in the Windows build
(`scripts/build-windows-dist.sh`). Open one with File > Open (`examples\scripting\lua\lua.okayscene`) and press Play.

The scene files are written by the engine itself: `test_scripting_examples --write-scenes` builds each scene (objects,
components, the folder's script files) and saves it with `SceneSerializer`, so a scene never drifts from its scripts. Run it
again after changing a script.

Each language scene has a Player and a Target. The Player falls onto the ground and counts its hits, moves right while the
Right arrow key is held, turns, plays `beep.wav` (`Okay.Audio.play("beep.wav")`: an exported game loads a sound when a
script names it), sets its animation's `speed`, writes `Score: n` on screen, has the camera
follow it, runs a timer, sends `ping` to Target every ten frames, crafts a torch from wood and cloth, saves and loads a slot,
adds a crate from `crate.okayprefab`, and adds `part.okayscene` over a few frames with a handler when it is done. The text
scripts use the OkayEngine script API (`docs/scripting/okay_api.md`); the visual-script scene uses the engine's own blocks.

The mixed scene has five relays, one per language (OkayScript, Lua, JavaScript, C#, visual script), passing a number round
the ring with `Okay.Events.send` and writing what each saw last into `Okay.Store`.

## Tests

`scripting_examples` (tests/test_scripting_examples.cpp) copies each folder into a temporary game folder, opens it with the
engine's loader alone, runs 150 frames and checks the engine state the scripts changed (positions, rotation, the hit count,
the sound playing, the animation parameter, the score text, the camera, the timer, the messages counted by Target's own
script, the inventory, the save slot, the crate and the scene part). The mixed scene runs 300 frames and checks that the
number went round the five relays. `examples_work` opens every example scene in the editor's way as well.

Not covered: a real exported build on Windows, sound output, a window.
