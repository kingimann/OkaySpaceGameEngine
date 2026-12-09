---
id: editor-ui-17
row: | editor-ui-17 | Editor forms in the Inspector's one look: Items, Loot & Recipes (Items and Recipes tabs), Weapons and Navigation put their labels in a column on the left; the Loot roll preview keeps its words off its bars; four more tool windows open bigger at 150% | Editor: Items, Loot & Recipes; Weapons; Navigation; Edit > Appearance > UI scale 1.50x | editor_layout built on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 17: one form look (labels on the left), the Loot preview's words off its bars

Owner request (2026-12-06): the editor should feel roomy and seamless, in one style. Round 17 (`docs/editor/editor_ui_audit.md`, batch
17, items 66 to 68) gives the editor's plain forms the Inspector's layout: each field's label in a column on the left and every box
starting at the same place. Before, the Items form, the Weapons form and Navigation's bake settings put each label after its field.

**Try it.** Use the editor (`Tools\OkayEngine.exe`). Try each step at **Edit > Appearance > UI scale 1.00x** and again at **1.50x**.
Close a window first if you already opened it before: a window you have sized keeps its saved size.

1. **Items.** Open **View > Editors & Tools > Items, Loot & Recipes** (a project with a few items helps; **+ New Item** makes one).
   Pick an item on the left. On the right, Id, Name, Description, Icon, Stack Size, Weight, Grid Size, Rarity Tier, Rarity Colour,
   Category, Tags, Old Names, Equip Slot, Use Action and Drop Prefab each have their label in a column on the left, and every box starts
   at the same place, as in the Inspector. Text boxes run to the right edge; number boxes keep their short width. Before, each label
   came after its box. Hover a label that ends in "..." to read it whole.
2. **Recipes.** On the **Recipes** tab pick a recipe: Makes, Count, Crafting Time (its box now shows "1.5 s"), Bench and Unlock are
   laid out the same way. The Ingredients and Also gives lists under them are unchanged.
3. **Loot roll preview.** On the **Loot Tables** tab pick a table with entries (**+ New Table**, then **+ Entry**). Under **Over ...  rolls**
   each item's name is on the left, then its bar, then "sample ... / roll    expected about ..." after the bar. No words are
   drawn over a bar any more. Make the window narrow: the numbers move under the bar, and in a very narrow window the name goes on a
   line of its own above the bar.
4. **Weapons.** Open **View > Editors & Tools > Weapons**, make or pick a weapon: its fields (Id, Name, Kind, Item, Damage, Range ...,
   the Swing or Gun section) have their labels on the left.
5. **Navigation.** Open **View > Editors & Tools > Navigation** in a scene (add a Nav Mesh Surface if it asks): the Bake Settings
   fields and the File field have their labels on the left. At 1.50x the window opens half again as big as at 1.00x (before it was
   always 400 x 620). The Scene View check boxes under it are unchanged.
6. **Other first sizes at 1.50x.** **Help > Scripting Reference**, the **Connect to Claude** window (turn on **View > Automation Link**) and a plugin's
   window open half again as big as at 1.00x, inside the editor window. At 1.00x they open as before.

For screenshots (developer settings): `OKAY_UI_ITEMS=1 OKAY_UI_CONTENT_DIR=<folder>` with `OKAY_UI_CONTENT_TAB=0/1/2` (round 16),
`OKAY_UI_PANEL=Weapons` with the new `OKAY_UI_WEAPON=<id>` (selects that weapon), `OKAY_UI_PANEL=Navigation`.

**Checked:** `editor_layout` (9692 checks, new: the preview row's layout), `okayui_port_ai_chat`, `okayui_port_console`,
`okayui_port_scenemanager`, `okayui_port_android` (goldens unchanged). Before / after screenshots on Linux (Xvfb, OpenGL on Mesa) of
the Items, Loot and Recipes tabs, Weapons and Navigation at 150% in 1280 x 800 and 1920 x 1080 and at 100% in 1280 x 800. The narrow
preview layouts (numbers under the bar, name above it) are checked by the test only, not in a picture; Scripting Reference, Connect to
Claude and plugin windows were not photographed.
**Not checked:** Windows, a real GPU, a real 150% display. The menu paths were read from the code, not clicked on a release.
