---
id: osone7
row: | osone7 | OkayScript: inventory leftovers, the selected hotbar item and the grid inventory through `Okay.Inventory`; the old names (`inv_add`, `inv_selected`, `grid_add` ...) still work | A script on an object, in `Tools\OkayEngine.exe` | New on `claude2/okayscript-one-front-7`; tested headless (`script_vm_aliases`, `inventory_script`), the editor steps are unverified |
---
## osone7. OkayScript: inventory and grid inventory through Okay.Inventory

What changed: five inventory functions are now shared engine API entries, so OkayScript and the visual-script nodes use
the same code: `Okay.Inventory.add_some` (adds what fits, gives back how many did not fit), `Okay.Inventory.selected_item`,
`Okay.Inventory.grid_add`, `Okay.Inventory.grid_fits` and `Okay.Inventory.grid_weight`. The old OkayScript names
`inv_add`, `inv_selected`, `grid_add`, `grid_fits` and `grid_weight` are second names for them and take the same
arguments as before.

Where: the editor, `Tools\OkayEngine.exe`. Open any 3D scene.

1. **GameObject > 3D Object > Cube**. **Add Component > Inventory**, set Capacity to 1 and Max Stack to 4. Then
   **Add Component > Inventory UI**.
2. **Add Component > Script**, choose OkayScript, and type:
   ```
   function on_start() {
     print(inv_add("pebble", 3));
     print(Okay.Inventory.add_some("pebble", 2));
     print(Okay.Inventory.selected_item());
   }
   ```
   Press **Play**. The Console should show `0` (all three fitted), `1` (one slot of 4 is full, so one is left over) and
   `pebble` (the item in the selected hotbar slot).
3. Make a second cube named `Bag` with **Add Component > Grid Inventory** (Cols 2, Rows 1). Add to the script:
   `print(grid_add("pebble", 1, "Bag")); print(Okay.Inventory.grid_add("pebble", 1, "Bag")); print(grid_fits("pebble", "Bag"));`
   Press **Play**. You should see `true`, `true`, then `false` (both cells are used).

Verified here: the headless tests `script_vm_aliases` (suite "inventory and grid inventory names": old and new names side
by side) and `inventory_script` (the old names in a full inventory scene). Not verified: the editor steps above (no
editor window is opened in these sessions), and whether the Console prints `true` or `1` for a yes.
