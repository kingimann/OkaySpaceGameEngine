---
id: osone6
row: | osone6 | OkayScript: spawners, logic switches and Actions lists through `Okay.Spawners` and `Okay.Logic`; the old names (`spawner_start`, `logic_press`, `run_action` ...) still work | A script on an object, in `Tools\OkayEngine.exe` | New on `claude2/okayscript-one-front-6`; tested headless (`script_vm_aliases`, `vs_registry_effect`), the editor steps are unverified |
---
## osone6. OkayScript: spawners and logic switches through Okay.*

What changed: spawners, Logic Sources and the no-code Actions lists can now be driven through the shared engine API, by
OkayScript and by the visual-script nodes alike: `Okay.Spawners.start / stop / alive` and `Okay.Logic.press / state /
fire_output / send_message / run_action / load_actions`. The old OkayScript names (`spawner_start`, `spawner_stop`,
`spawner_alive`, `logic_press`, `logic_state`, `fire_output`, `send_message`, `run_action`, `actions_load`) are now
second names for the same code, so both spellings do exactly the same thing. The full list is in
[okay_api.md](../scripting/okay_api.md) and [engine_api.md](../engine_api.md).

Where: the editor, `Tools\OkayEngine.exe`. Open any 3D scene.

1. **GameObject > 3D Object > Cube**, name it `Gate`. **Add Component > Logic Source** and set its kind to **Relay**.
2. Make a second cube. **Add Component > Spawner**, turn **Auto Start** off, and give it a template or a prefab.
3. On the second cube **Add Component > Script**, choose OkayScript, and type:
   ```
   var t = 0; var step = 0;
   function on_update(dt) {
     t = t + dt;
     if (step == 0 && t > 1) { step = 1; Okay.Spawners.start(); Okay.Logic.press("Gate"); }
     if (step == 1 && t > 4) { step = 2; spawner_stop(); print(Okay.Spawners.alive()); print(logic_state("Gate")); }
     if (step == 2 && t > 5) { step = 3; Okay.Logic.run_action("move 0 1 0"); }
   }
   ```
   Press **Play**. You should see the spawner start making copies after one second, stop after four, and the Console
   print how many are alive, then `true` (the Relay was switched on). After five seconds the cube jumps up by one unit.
4. Change `Okay.Spawners.start()` to `Okay.Spawners.start("Gate")` and press **Play** again. The Console shows one
   warning, `'Gate' has no Spawner (add one in the Inspector)`, and the script keeps running.

Kept as they are, on purpose: the build-mode names (`build_enter`, `build_toggle` ...) still drive the scene's first
Build Mode, and the navigation names (`nav_move_to`, `grid_move_to` ...) still take an optional name first and answer
1 or 0. Old game scripts that use them behave as before.

Verified here: the headless tests `script_vm_aliases` (suite "spawner and logic names": old and new names side by side)
and `vs_registry_effect` (each new node changes the scene). Not verified: the editor steps above (no editor window is
opened in these sessions).
