---
id: osone10
row: | osone10 | OkayScript: item info, crafting, pickups, loot and behavior trees through `Okay.Inventory` and the new `Okay.Behavior`; the old names (`item_def`, `craft`, `loot_roll`, `bt_set`, `bt_run` ...) still answer as before | A script on an object, in `Tools\OkayEngine.exe`; the shipped `examples\behavior_trees\GuardBrain.okaybt` | New on `claude2/okayscript-one-front-10`; tested headless (`script_vm_aliases`, `inventory_script`, `behavior_tree`), the editor steps are unverified |
---
## osone10. OkayScript: item info, crafting, loot and behavior trees through Okay.Inventory and Okay.Behavior

**What it is.** Seven more functions are shared engine API entries, so OkayScript and the visual-script nodes use the
same code: `Okay.Inventory.item_info`, `spawn_pickup` and `roll_loot`, and a new area `Okay.Behavior` with
`set_value`, `value`, `run` and `stop` (the Behavior Tree Runner and its blackboard). The old OkayScript names
`item_def`, `craft`, `can_craft`, `spawn_pickup`, `loot_roll`, `bt_set`, `bt_get`, `bt_run` and `bt_stop` run the same
code, take the same arguments and still answer 1 or 0 for yes / no. New: a missing Crafting or Behavior Tree Runner,
or a tree file that does not load, writes one warning to the Console (the answer stays 0).

**Steps.** In the editor, `Tools\OkayEngine.exe`, open any 3D scene with a floor.
1. **GameObject > 3D Object > Capsule**, name it `Hero`. **Add Component > Inventory** and **Add Component >
   Behavior Tree Runner**.
2. Copy `examples\behavior_trees\GuardBrain.okaybt` from the release folder into the project's `Assets` folder.
3. On `Hero`, **Add Component > Script**, choose OkayScript, and type:
   ```
   function on_start() {
     print(bt_set("hp", 7));
     print(bt_get("hp"));
     print(Okay.Behavior.value("hp"));
     print(spawn_pickup("stone", 2, 2, 0, 0));
     print(craft("plank"));
     print(bt_run("Assets/GuardBrain.okaybt"));
     print(Okay.Behavior.stop());
   }
   ```
   Press **Play**.

**What you should see.** The Console shows `1`, `7`, `7`, the name of a new pickup object (a stack of two stones
lies on the floor two units to the side), then `0` and one warning that `Hero` has no Crafting, then `1` (the tree
started) and `true` or `1` (it stopped). Add **Add Component > Crafting** with a recipe for `plank` and enough of its
parts in the Inventory, and `craft("plank")` prints `1`.

**Status.** Verified here: the headless tests `script_vm_aliases` (suites "item info, crafting, pickups and loot" and
"behavior tree names": old and new names side by side), `inventory_script` and `behavior_tree` (every old name with its
exact answers). Not verified: the editor steps above (no editor window is opened in these sessions), the exact
warning text, how the Console prints a yes, and how a pickup of an item the project's item list does not define looks.
