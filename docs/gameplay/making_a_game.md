# Make your first game

> **What this is:** This walks you from an empty editor to a shipped, double-clickable game in a few minutes.
>
> **Status:** Reference page for this feature. Kept as written; not extended (rule 5).
>
> **Last checked:** 2026-11-29 (repo paths, code names in backticks, `OKAY_*` variables and links checked against the tree; the text itself was not re-checked).

This walks you from an empty editor to a shipped, double-clickable game in a few
minutes. It uses only what ships in the box — no plugins, no external tools.

## 1. Open the engine

Run **`OkaySpace.exe`** (Windows), the launcher. Creating or opening a project
there starts the editor (`Tools/OkayEngine.exe`): docked Hierarchy, Scene,
Inspector, Console, Project, Services, and Script Editor panels around a 2D/3D
viewport. The folder layout is in [packaging.md](../release/packaging.md).

## 2. Start a project

Open the **Launcher**, go to the **Create** tab, enter a project Name and
Location, then pick a template — the editor opens with the project folder and
starting scene already created. Templates include:

- **2D Scene** / **3D Scene** — a camera + a starter object.
- **Platformer** / **Top-Down** — playable, component-wired starters.
- **Main Menu** — a title screen with buttons.

Coin Collector, Snake, Brick Breaker, Inventory and Humanoid are no longer
offered when you create a project (removed 2026-11-16). Projects already made
from them still open and play. Pick **Platformer** to see a working game, or
**2D Scene** to build from scratch. Press the green **▶ Play** in the toolbar to run it; **■ Stop** restores
the exact pre-play state.

## 3. Build a scene from scratch

1. **GameObject → 2D Object → Sprite** (or right-click the Hierarchy). It appears as a
   colored quad in the viewport.
2. Select it; in the **Inspector** set its Transform, **Color**, **Size**, an
   optional **Texture** (a PNG next to your scene), **Sort Order** (layering),
   and **Flip X/Y**.
3. **Add Component** (searchable) to attach more: `Rigidbody2D` + `Box Collider
   2D` for physics, `Mover`/`Spinner`/`Lifetime` for no-code motion,
   `CameraFollow` to chase a target, `Text` for a HUD, `Audio Source` for sound,
   a `Sprite Animator` for frame animation, or a **Script**.

## 4. Script behavior

Add a **Script (OkayScript)** component and open the **Script Editor** panel
(or edit the file in your own IDE). A script defines `start()`, `update(dt)`, and
optional `on_trigger()` / `on_collision()`:

```c
function update(dt) {
    move(axis_x() * 5 * dt, axis_y() * 5 * dt);   // WASD / arrow movement
    if (key_down("space")) { play_sound(); }
}
function on_trigger() {                            // touched a trigger collider
    prefs_set("score", prefs_get("score") + 1);    // shared, persistent score
    destroy();
}
```

OkayScript has loops, functions, strings, math, input (keyboard + mouse),
`spawn`/`destroy`, `load_scene`, physics `raycast_hit`/`overlap`, component
control (`set_text`/`set_color`/`set_texture`/`flip_x`), and `prefs_*` save data.
Full reference: [`scripting.md`](../scripting/scripting.md#okayscript-1).

## 5. Play, then ship

- **▶ Play** runs the real lifecycle — scripts, physics, audio, particles.
- **File → Build Settings…** (Ctrl+B): pick a name and folder. The editor writes
  `game.okayscene`, copies the player runtime as `<YourGame>.exe`, and copies
  every texture / sound / animation frame the scene uses.
- The output folder is a self-contained game: double-click `<YourGame>.exe`.
  Move with WASD or the arrow keys; press **Esc** to quit.

## Time and the loop

A frame never steps by more than a clamp (a breakpoint or an alt-tab does not become one giant step), pausing is by reason so a pause menu and a cutscene do not un-pause each other, and the same loop gives you slow motion, hit stop, frame stepping, fixed-rate capture for screenshots and video, and a recording of a session's frame times you can replay in a test:

```cpp
GameLoop loop;
loop.OnUpdate = [&](float dt) { scene.Update(dt); };
while (loop.BeginFrame(MeasureFrameSeconds())) Draw(loop.Alpha());

Time::HitStop(0.08f);                    // a freeze frame on impact
Game::PushPause("menu");                 // ... Game::PopPause("menu")
Game::RequestQuit("level cleared", 0);   // an exit code for the shell
loop.RequestStep();                      // while paused: one frame at a time
loop.SetCapture(60.0f, 600);             // exactly 600 frames at 60 fps, whatever the machine does
```

See [`loop_and_time.md`](../engine/loop_and_time.md) for every call, the clocks (`Clock::Get("ui")` keeps animating while the game is paused), recording and replaying frame times, frame statistics, and how to move the player onto `GameLoop`.

## Where to go next

- [`editor.md`](../editor/editor.md) — every panel and the Build pipeline.
- [`scripting.md`](../scripting/scripting.md#okayscript-1) — the full OkayScript language + builtins.
- [`visual_scripting.md`](../scripting/visual_scripting.md) — node-graph scripting.
- [`steam_release.md`](../release/steam_release.md) — shipping on Steam.

## The Player Controller

A first- or third-person character has exactly one controller component:
**Player Controller** (*Add Component > Gameplay > Player Controller (first /
third person)*). The **View** setting at the top of its Inspector panel says
which views the player has:

- **First Person only**: the eye camera. No toggle.
- **Third Person only**: the orbit camera. No toggle.
- **Both (toggle between them)**: a key (V by default, or the gamepad Back
  button) switches, and the camera blends. The Both section holds the start
  view, whether the toggle is allowed, the key, **Switch Blend Time**, easing,
  **Snap**, **Eye Offset**, **Third Person Distance** and **Shoulder Offset**.

Disabling a view is that one choice: there is no second component to remove.
A view that is off has no settings in the panel and nothing of it is saved, so
switching back to Both gives that view its defaults again (Undo, Ctrl+Z, brings
the old ones back). Everything else lives in sections of the same panel:
movement, jump, sprint, crouch, prone, lean, slide, dodge, vault and mantle,
foot IK, the first-person eye, bob and zoom, the third-person orbit, aim and
spring arm, and **Set Character Model...**. Under that button the panel
shows how many humanoid bones the model has, and whether Foot IK, Look-At
and an Animator are on the player. **Wire animation and IK** adds only the
ones that are missing, and matches empty animation slots by name. Press it
again and it leaves a graph, a clip choice, and any IK weight you already
set. **Open Animator** opens the state graph. Clip slots stay in the
Character Model panel above the controller. A model with fewer than 8
humanoid bones is told so, and the button does not invent foot or look IK
for it. Right-click that model and choose **Map Humanoid Bones** or **Rig
Model (Humanoid)**. First Person Hands, head hiding,
ragdolls, multiplayer ownership and the scripting calls work as before.

Scripts: `set_view(0 or 1)` and `get_view()` (and the Player Controller type's
`SetView`, `GetView`, `SetViewMode(0 first only, 1 third only, 2 both)`).
`set_view` only switches when the View is Both.

**Older scenes.** A scene saved with the separate First Person Controller,
Third Person Controller and Player View components loads into one Player
Controller with the same settings. One controller gives that view only; both
give Both, with the Player View's start view, key and toggle setting. A player
with one controller and the toggle on becomes Both. Saving writes only the new
`playercontroller` record, and its `pcfirst...` and `pcthird...` sections, so a
build from before this change cannot open that scene.
A lone First Person or Third Person Controller with no Player View (for
example one added from code) is saved the same way, as a Player Controller
with that one view, so saving a loaded scene again gives the same text. Older
files with a bare `fpctrl` or `tpctrl` record still load as before.

**One controller, no Humanoid (2026-11-17).** There is nothing else to add for
a walking first- or third-person character: *GameObject > Player > Player
Controller (first / third person)* and the New Project template **First / Third
Person** both make the same Player Controller, and the View setting picks the
views. The separate First Person, Third Person and Humanoid entries are gone from
the menus and template lists (the old template titles still build when passed as
`--template`). The Humanoid starter was only a Character with Foot IK and a
third-person controller; a scene saved from it opens as a Player Controller (View:
Third Person) with its Foot IK, Root Motion and speeds kept. Third Person
Shooter stays: it is a different game mode (left mouse fires `on_fire`, the body
always faces the camera) with its own settings. Top Down, Vehicle, 2.5D
Platformer, Click To Move, Free Roam and the NPC controller are other kinds of
game and stay. **Humanoid Retarget** (maps an imported rig's bones) is an
animation tool, not a controller, and stays.

## Controller movement extras

The Player Controller and Character Controller 3D
share these movement niceties:

- **Step Offset** (default 0.35): stairs and curbs up to this height are
  climbed automatically instead of stopping the player. 0 disables.
- **Slope Limit** (default 50 deg): terrain steeper than this can't be
  climbed — the uphill velocity is cancelled and the player slides back
  down. 0 disables.
- **Fall Reset Y** (default -100): falling below this world height teleports
  the player back to spawn (with a console hint about missing colliders).

**Slopes, steps and the player numbers.** Select the player and open the Player Controller panel: **Slope Limit** is the steepest
ground (degrees, 50 by default) the body may stand on and climb (box, mesh and heightmap ground all count; steeper ground slides it
back; 0 = no limit) and **Step Offset** is the highest step it climbs by itself (0.35 m; 0 = off). Both are saved with the scene. A
body standing still on ground it may stand on is held still, walking down stairs keeps it on the treads, a jump off a moving platform
keeps the platform's speed, and walking into a wall at an angle slides you along it. Press **F3** in the player (or open the Game view
stats in the editor) to see grounded or in the air, the slope, speed and what you stand on. `OKAY_OLD_PLAYER=1` brings the old
behaviour back for comparing. Details and numbers: `docs/status/player_audit.md`; the course to walk: `examples/player`.

## Crouch and prone

- **Crouch Key** (default Ctrl) and **Prone Key** (default Z) — tap to toggle
  (**Toggle Stance** on) or hold.
- **Gamepad:** tap the **Stance Pad Button** (default B) to crouch / stand
  up, hold it (**Hold For Prone**, 0.4 s) to drop prone.
- **Allow Prone** switches lying down off entirely.
- **Resize Body** (on by default): crouching and prone really make the
  player shorter — the collider shrinks to **Crouch Height** / **Prone
  Height** (fractions of the standing body), so you can crawl under low
  cover. Standing up is refused while something is overhead; in toggle mode
  the player stands up by itself once clear (from prone it settles for a
  crouch if only that fits).
- Prone moves at **Prone Speed** with a crawl animation; you can't sprint or
  jump while crouched or prone.
- Stance changes take time: by default 0.25 s to crouch or stand from a
  crouch, 0.5 s between crouch and prone, 0.8 s to get up from prone. The
  collider, the camera and the speed limit all follow the body through the
  change, and changing your mind halfway carries on from where the body is.
  Set the times under **Stance changes** on the player's Animator.
- The other movement controllers — Character Controller 3D, Third Person
  Shooter, Top Down, Click To Move and NPC — have the same options under
  their **Crouch / prone** fold (keys, toggle or hold, Allow Prone, Resize
  Body, speeds, heights). Top Down starts with prone off; Click To Move and
  NPC have no keys by default. A script, a cutscene or an AI sets the stance
  with `SetStance(0 stand / 1 crouch / 2 prone)` on any of the controllers.

## Mover, Spinner, Lifetime and spawning

The no-code motion components take a **Space**:

- **Mover** (default Local): *Local* moves in the parent's frame (the world frame for an object with
  no parent), *World* moves in world units per second whatever the parent does, *Self* flies along the
  object's own axes (a bullet that moves where it points).
- **Spinner** (default Self): the vector is the axis of spin and its length the degrees per second.
  *Self* spins around the object's own axes, *Local* around the parent's, *World* around the scene's.
  A spin about several axes comes out the same at 30 and 240 FPS.
- **Lifetime** destroys the object (and its children) after **Seconds**. Zero or less ends it on the
  first frame, a very large number is as good as forever. Disabling the component pauses the timer,
  and a saved game keeps the seconds already lived.

From C++ (a script component, a spawner):

```cpp
GameObject* b = scene.Instantiate(*bulletTemplate, muzzle->Position(), muzzle->Rotation());
GameObject* c = scene.Duplicate(*crate);                  // "Crate (1)", same parent, next to the original
scene.Destroy(b, 2.0f);                                   // in two seconds; DestroyImmediate(b) for tools and tests
```

See `scene_hierarchy_search.md` for the full list (Transform helpers, queries, bounds) and
`layers_tags_cameras.md` for tags, layer names and the collision matrix.
