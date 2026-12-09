---
id: editor-ui-16
row: | editor-ui-16 | Editor at 150%: Frame on the Visual Script graph never draws the blocks smaller than at 100% and keeps them off its minimap, the minimap and "What is this?" card grow with the UI scale, tool windows open inside the editor window, and the Loot tab keeps three rows in view | Editor: Edit > Appearance > UI scale 1.50x; Visual Script (press Home), Input Actions, Weapons, Scene Manager, Localization, Items, Loot & Recipes | editor_layout and okayui_visual_script_app built on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 16: the Visual Script canvas at 150%, windows that open inside the editor

Owner request (2026-12-06): the editor should feel roomy at every UI scale, in one style. Round 16 (`docs/editor/editor_ui_audit.md`,
batch 16, items 62 to 65) fixes the Visual Script canvas at 150% (audit item 62, left open in round 15) and the first sizes of the tool
windows that rounds 7 to 15 did not look at.

**Try it.** Use the editor (`Tools\OkayEngine.exe`) with **Edit > Appearance > UI scale** at **1.50x**. Close a window first if you
already opened it before: a window you have sized keeps its saved size, so the new first size shows only the first time.

1. **Visual Script Frame All.** Make the editor window about 1920 x 1080. Open **View > Editors & Tools > Visual Script**, add a few
   blocks in a row (or open a graph you have) and press **Home** (Frame All). The zoom in the bottom-right corner is the same or larger
   than before (the sample graph: 57%, before 52%), so the block text is a little bigger; the blocks are never smaller on screen than
   at 1.00x. If the graph is then wider than the canvas, its left end (where the flow starts) stays in view and you pan to the rest. No
   block sits under the minimap in the bottom-right corner, and the minimap is half again as big as at 1.00x.
2. **The "What is this?" card.** Click a block: its card opens above the minimap. At 150% it is half again as wide, and its **Hide**
   button shows its whole word (before, "Hide" ran off the button).
3. **At 1.00x nothing changes** in the Visual Script window (the same pixels as before), except that Frame All moves a graph whose
   block would have landed under the minimap (it then shows the graph a little smaller, clear of the minimap).
4. **Windows open inside the editor.** Make the editor window about 1280 x 800. Open **View > Editors & Tools > Input Actions**: it
   opens inside the editor window, under the menu bar (before, 1350 x 900, over the menu bar and past the edges). The same holds for
   Visual Script, the Script Editor, Audio Mixer, History and the other panels of that kind.
5. **Weapons, Scene Manager, Localization.** Open each (View > Editors & Tools > Weapons, Localization; View > Panels > Scene Manager):
   they open half again as big as at 1.00x, inside the editor window. In Scene Manager a scene's row shows Delete, the arrows and **Set
   start** whole (before it was cut at "De"); in Localization the toolbar shows **Pseudo-localize** and **Preview** whole.
6. **Loot tab in a small window.** Still at about 1280 x 800, open **Items, Loot & Recipes**, **Loot Tables**, and pick or make a table
   with three entries: the three rows and **+ Entry** show above the roll preview (before, one and a half rows); the preview scrolls.
   At 1.00x the Loot tab is as before.

For screenshots (developer settings): `OKAY_UI_VS=1` (Visual Script with a sample graph; add `OKAY_UI_VSSEL=1` to select a block),
`OKAY_UI_PANEL=Input Actions` (any panel by its name; "Items, Loot & Recipes" now works too), `OKAY_UI_ITEMS=1
OKAY_UI_CONTENT_DIR=<folder>` (Items, Loot & Recipes at its first size on that folder; `OKAY_UI_CONTENT_TAB=1` for Loot).

**Checked:** `editor_layout` (new: the zoom limits, the Visual Script's 100% formula and 150% floor, the minimap corner, the Loot preview
height) `okayui_visual_script_app` (one golden regenerated: the hosted graph now clears the minimap at 100%) and
`okayui_visual_script_work`. Before / after screenshots on Linux (Xvfb, OpenGL on Mesa) at 100% and 150%, in
1280 x 800 and 1920 x 1080; at 100% the Visual Script canvas was compared pixel by pixel.
**Not checked:** Windows, a real GPU, a real 150% display. The menu paths were read from the code, not clicked on a release.
**Still open:** the Items form's labels sit after their fields, unlike the Inspector (audit item 66).
