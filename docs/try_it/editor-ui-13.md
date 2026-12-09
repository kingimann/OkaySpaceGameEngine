---
id: editor-ui-13
row: | editor-ui-13 | Editor at 150%: the Animator, Behavior Tree and Dialogue graphs grow with the UI scale, the Animator's and Behavior Tree's side panels and the Parameters table are roomier, the Visual Script editor's dialogs fit their buttons, the Loot / Recipes tables and the Timeline's keys grow with the scale, and the Profiler's readouts wrap instead of running off | Editor: Edit > Appearance > UI scale 1.50x in a small window (about 1280 x 800); Animator with a state machine, Behavior Tree, Dialogue, a Visual Script's File > Open / Save As, Items / Loot / Recipes, a Timeline sequence, Profiler | editor_layout and every okayui_* test on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 13: the Animator, the Visual Script dialogs, Behavior Tree, Dialogue, Items / Loot / Recipes, Timeline, Profiler

Owner request (2026-12-06): the editor should feel roomy at every UI scale, never cramped, in one style. Round 13 looked at windows
earlier rounds had not photographed with content and fixed what was cramped or cut at 150% (`docs/editor/editor_ui_audit.md`,
batch 13, items 48 to 54). **What moves at 1.00x:** the Animator's Parameters table has a wider Type column (it showed "Floa" /
"Trig"), "yes" / "no" sit level with the row and the help text wraps, and the help line under the graph leaves out its last hint
instead of running under the minimap; the Visual Script editor's Save As, name and Rename boxes are a
few pixels taller and its Open / Recipes / Templates lists a little shorter, so their buttons stay inside the box; Recipes' Crafting
Time field is wider; table headers no longer show a "##..." name; on the Timeline a short value label that does not fit is left out
instead of cut, and camera-shake labels no longer overlap; in a narrow Profiler the "60 / 30 FPS" note and the CPU / GPU / avg
readout go on the next line instead of running off. The graphs, the side panels, Items, Loot and Dialogue are as before at 1.00x.

**Try it.** Use the editor (`Tools\OkayEngine.exe`) with **Edit > Appearance > UI scale** at **1.50x** and the editor window about
1280 x 800, unless a step says otherwise.

1. **Animator.** Select an object with an Animator state machine and open **View > Editors & Tools > Animator**. At the same zoom the state boxes are half again as big, so their names and clip lines have room (the zoom in the corner
   is the one you chose; 100% means the 100% size times the UI scale). In a 1280 x 800 window **Frame** fits the whole graph at about
   50%, so the boxes look small and the arrow labels hide: zoom in with the wheel, or use a bigger window. The minimap is bigger, and
   the help line at the bottom stops before it (it leaves out its last hints when the window is narrow). The side panel on the right
   is half again as wide and all its tabs (Animator, Params, Layer, Issues, Clips) show. Open **Params**: the Type column shows
   "Float" / "Trigger" whole (before, the boxes were empty and the headers read "##Type" and "Used##"), and the help text wraps.
   Open **Layer**: the texts wrap at the panel's edge. At 1.00x the graph and side panel look as before.
2. **Visual Script dialogs.** Open a Visual Script and use **File > Open**, **File > Save As**, **Rename** on a comment's right-click menu,
   **Graph > Pick a Recipe...** and **Graph > Templates...**. Every box holds its fields, its list and its buttons with
   room under them (before, at 150% the buttons ran past the box's bottom; at 100% Save As's and the comment box's buttons hung over
   its edge too).
3. **Behavior Tree.** Open a behavior tree (**View > Editors & Tools > Behavior Tree**). At the same zoom the nodes are half again as big with
   their titles and guards whole (in a small window Frame fits the tree at a lower zoom; zoom in with the wheel); the toolbar's last buttons go on a second line instead of running off the right edge; the side panel and the
   node palette are wider. The **Blackboard** tab's remove column has room.
4. **Dialogue.** Open a dialogue (**View > Editors & Tools > Dialogue**). The node boxes are half again as big and their lines fit.
5. **Items / Loot / Recipes.** Open **View > Editors & Tools > Items, Loot & Recipes** and its **Loot** tab with a loot table: the rows are roomier and the Weight /
   From / To / Chance columns grow with the scale (the roll preview grows too when the panel is tall enough, and is never
   pushed out of view); the hint after **+ Entry** wraps onto its own lines when it does not fit; in a narrow panel they shrink together so the Item column and the Copy / Remove
   buttons stay whole. On **Recipes**, the Crafting Time field is wide enough for its number (at 1.00x too).
6. **Timeline.** Open **View > Editors & Tools > Timeline** with a sequence (for example `examples/cutscene/intro.okayseq`). The key diamonds are bigger and easier to hit; a
   short value next to a close key is left out instead of cut to "0." (hover the diamond to see it); camera-shake keys' labels no
   longer overlap.
7. **Profiler.** Open **View > Panels > Profiler** and make the panel narrow: "16.7ms=60FPS  33.3ms=30FPS" and the
   "CPU ... GPU ... | avg ... peak ..." readout go on the next line instead of running off the right edge.

For screenshots (developer settings): `OKAY_UI_ANIMGRAPH=demo` gives the selected object a sample Animator graph (states, a blend
tree, parameters, an Any State transition, a second layer) and opens the Animator; `OKAY_UI_VS_POPUP=open` (or `saveas`, `prompt`,
`rename`, `recipes`, `templates`) opens that Visual Script dialog.

**Checked:** `editor_layout` (new: the canvas scale, the side panel's width at 100% exactly the old one and at 150% in whole pixels,
a key label whole or not at all, the Visual Script dialogs' heights and lists at 100%, 150% and 200%, the loot columns giving way),
`okayui_editor_panels` (golden `editorpanels_profiler_paused` regenerated: the FPS note has its own line, see 7), every other
`okayui_*` test (70 tests with `editor_layout`, 0 failures). Before / after screenshots on Linux (Xvfb, OpenGL on Mesa) at 100% and
150%.
**Not checked:** Windows, a real GPU, a real 150% display, a 1920 x 1080 window at 150% (in 1280 x 800 the Animator's wider side
panel leaves less room, so Frame All zooms out further and hides arrow labels). The menu paths were read from the code, not clicked
on a release. **Still open:** the OkayUI-screen Hierarchy (audit item 8).
