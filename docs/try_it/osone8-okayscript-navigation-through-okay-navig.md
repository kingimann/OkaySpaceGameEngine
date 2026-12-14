---
id: osone8
row: | osone8 | OkayScript: walking agents, grid paths, grid costs and blocked cells through `Okay.Navigation`; the old names (`nav_move_to`, `grid_block` ...) still take a name first and answer 1 / 0 | A script on an object, in `Tools\OkayEngine.exe` | New on `claude2/okayscript-one-front-8`; tested headless (`script_vm_aliases`), the editor steps are unverified |
---
## osone8. OkayScript: navigation through Okay.Navigation

What changed: the navigation functions are now shared engine API entries, so OkayScript and the visual-script nodes
use the same code: `Okay.Navigation.move_to`, `stop`, `arrived`, `remaining` (Nav Mesh Agent), `grid_move_to`,
`grid_move_cell`, `grid_stop`, `grid_arrived` (Grid Path Agent 2D), `set_tile_cost`, `set_cell_cost` (Grid Cost Layer),
`block_cells` and `unblock_cells` (Grid Obstacle 2D). The object they act on is the last argument, like every `Okay.*`
call. The old OkayScript names (`nav_move_to`, `nav_stop`, `nav_arrived`, `nav_remaining`, `grid_move_to`,
`grid_move_cell`, `grid_stop`, `grid_arrived`, `grid_set_tile_cost`, `grid_set_cell_cost`, `grid_block`,
`grid_clear`) run the same code and still work as before: an object name may come first, and they answer 1 or 0.
The one difference: a missing agent now writes one warning to the Console (the answer is still 0).

Where: the editor, `Tools\OkayEngine.exe`. Open any 3D scene with a floor (a large plane is enough).

1. **GameObject > 3D Object > Capsule**, name it `Guard`. **Add Component > Nav Mesh Agent**.
2. Make a cube. **Add Component > Script**, choose OkayScript, and type:
   ```
   var step = 0;
   function on_update(dt) {
     if (step == 0) { step = 1; print(nav_move_to("Guard", 5, 0, 5)); }
     if (step == 1 && Okay.Navigation.arrived("Guard")) { step = 2; print("arrived"); Okay.Navigation.move_to(Vector3(0, 0, 0), "Guard"); }
   }
   ```
   Press **Play**. The Console should show `1`. The capsule walks to (5, 0, 5), the Console shows `arrived`, and it
   walks back to the middle.
3. Change the first call to `nav_move_to("Cube", 5, 0, 5)` (the cube has no agent). Press **Play**. The Console shows
   `0` and one warning that the cube has no NavMeshAgent; the script keeps running.

Verified here: the headless test `script_vm_aliases` (suite "navigation names": the old names with and without a
leading name, their 1 / 0 answers, and the new names side by side). Not verified: the editor steps above (no editor
window is opened in these sessions), in particular whether the capsule walks without a baked navmesh.
