---
id: osone9
row: | osone9 | OkayScript: inventory slots, giving items, equipment and dropping through `Okay.Inventory`; the old names (`inv_has`, `inv_slot`, `equip`, `drop_item` ...) still answer 1 / 0 as before | A script on an object, in `Tools\OkayEngine.exe` | New on `claude2/okayscript-one-front-9`; tested headless (`script_vm_aliases`, `inventory_script`), the editor steps are unverified |
---
## osone9. OkayScript: inventory slots and equipment through Okay.Inventory

What changed: eleven more inventory functions are shared engine API entries, so OkayScript and the visual-script
nodes use the same code: `Okay.Inventory.has`, `slot`, `set_slot`, `capacity`, `select_slot`, `move_stack`, `give`,
`equip`, `unequip`, `equipped` and `drop`. The old OkayScript names (`inv_has`, `inv_remove`, `inv_count`,
`inv_clear`, `inv_slot`, `inv_set_slot`, `inv_capacity`, `inv_select`, `inv_move`, `inv_transfer`, `equip`,
`unequip`, `equipped`, `drop_item`) run the same code, take the same arguments and still answer 1 or 0 for yes / no.
New: a missing Inventory, Equipment or Inventory UI, or an unknown equipment slot name, now writes one warning to the
Console (the answer stays what it was).

Where: the editor, `Tools\OkayEngine.exe`. Open any 3D scene with a floor.

1. **GameObject > 3D Object > Capsule**, name it `Hero`. **Add Component > Inventory**, **Add Component > Inventory
   UI** and **Add Component > Equipment**.
2. Make a cube named `Chest` with **Add Component > Inventory**.
3. On `Hero`, **Add Component > Script**, choose OkayScript, and type:
   ```
   function on_start() {
     inv_add("stone", 5);
     print(inv_has("stone", 5));
     print(Okay.Inventory.has("stone", 6));
     print(inv_transfer("Chest", "stone", 2));
     print(Okay.Inventory.slot(0));
     print(Okay.Inventory.drop("stone", 1));
   }
   ```
   Press **Play**. The Console should show `1`, `false` (or `0`), `2` (two stones moved to the chest), the first slot
   as `["stone", 2]`, and `1`; one stone lies on the ground in front of the capsule.
4. Add `print(equip("Head", "stone"));` and press **Play** again. It prints `0` (a stone does not fit the Head slot).
   Change it to `equip("Hat", "stone")`: it prints `0` and the Console warns that there is no equipment slot called
   'Hat'.

Verified here: the headless tests `script_vm_aliases` (suite "inventory slots and equipment": old and new names side
by side) and `inventory_script` (every old name with its exact answers). Not verified: the editor steps above (no
editor window is opened in these sessions), and exactly how the Console prints a list and a yes.
