# Scripts in exported games, and the scripting examples

> **Unfinished (2026-11-30):** the scripts, prefabs, sounds and level parts are in `examples/scripting/`, but the scene files
> (`<language>.okayscene`) are not made yet, so nothing there runs and the Windows build does not check for them.
> `scripting_examples` prints NOT RUN for each until they exist. Next step: build each scene with the engine and save it.

> **What this is:** how an exported game runs its scripts without the editor, and the example scenes (one per language and
> one mixed) that show and test it.
> **Last checked:** 2026-11-30 (branch `claude2/script-tools-1`).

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

Each language scene has a Player and a Target. The Player falls onto the ground and counts its hits, moves right while the
Right arrow key is held, turns, plays a sound, sets its animation's `speed`, writes `Score: n` on screen, has the camera
follow it, runs a timer, sends `ping` to Target every ten frames, crafts a torch from wood and cloth, saves and loads a slot,
adds a crate from `crate.okayprefab`, and adds `part.okayscene` over a few frames with a handler when it is done. The text
scripts use the OkayEngine script API (`docs/scripting/okay_api.md`); the visual-script scene uses the engine's own blocks.

The mixed scene has five relays, one per language (OkayScript, Lua, JavaScript, C#, visual script), passing a number round
the ring with `Okay.Events.send` and writing what each saw last into `Okay.Store`.

## Tests

`scripting_examples` (tests/test_scripting_examples.cpp) copies each folder into a temporary game folder, opens it with the
engine's loader alone, runs 150 frames and checks the engine state the scripts changed (positions, rotation, the hit count,
the sound playing, the animation parameter, the score text, the camera, the timer, the messages counted by Target's own
script, the inventory, the save slot, the crate and the scene part). A language whose build does not have the OkayEngine API
bound yet is printed as NOT RUN with the reason and is not counted as passing; `examples_work` skips its scene with the same
reason. The visual-script scene always runs.

Unverified until the language branches land: the four text-language scenes and the mixed scene (they need the OkayEngine
API in each language). Not covered: a real exported build on Windows, sound output, a window.
