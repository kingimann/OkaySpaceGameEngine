---
id: editor-ui-15
row: | editor-ui-15 | Editor at 150%: Frame on the Animator, Behavior Tree and Dialogue keeps the nodes clear of the minimap, their minimaps and help lines grow with the UI scale and stop before the minimap, the Timeline and Items windows open bigger, and the Blackboard and Parameters rows line up | Editor: Edit > Appearance > UI scale 1.50x; Animator, Behavior Tree (Blackboard tab), Dialogue, Timeline; press Frame | editor_layout and every okayui_* test built on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 15: graphs clear of the minimap, rows that line up

Owner request (2026-12-06): the editor should feel roomy at every UI scale, in one style. Round 15 (`docs/editor/editor_ui_audit.md`,
batch 15, items 58 to 61 and 8) fixes what a re-check of the windows changed in rounds 7 to 14 found at 150%.

**Try it.** Use the editor (`Tools\OkayEngine.exe`) with **Edit > Appearance > UI scale** at **1.50x** and the editor window about
1280 x 800, unless a step says otherwise.

1. **Animator: Frame clear of the minimap.** Select an object with an Animator state machine, open **View > Editors & Tools > Animator**
   and press **Frame** (or F). No state box and no arrow label is under the minimap in the canvas's bottom-right corner (before, the
   minimap covered the right end of Idle and half of Locomotion). The zoom in the corner stays the same as round 14 (about 71%); the graph
   only moved up. Untick **Minimap** and press **Frame** again: the graph is framed exactly as in round 14.
2. **Behavior Tree and Dialogue.** Open a behavior tree (**View > Editors & Tools > Behavior Tree**) and a dialogue (**View > Editors &
   Tools > Dialogue**), press **Frame**: no node under the minimap. The minimap is half again as big at 150%, and the help line under the
   graph ("drag: move ...") stops before the minimap, leaving out its last hints when there is no room (before, it ran under the minimap
   and off the canvas). If the canvas is narrow (under about 540 px at 150%), the minimap hides, as the Animator's does; widen the window
   to see it. At 1.00x the Behavior Tree's help line also stops before the minimap now.
3. **Blackboard.** In the Behavior Tree, click **Blackboard**, then **+ Perception keys**. The `lastSeen` vector shows numbers that fit
   their three boxes (at 150% in a narrow panel "0 0 0", before "0.00( 0.00( 0.00("). Each row's **x** button is as tall as the fields and
   level with them (before it sat at the row's top). At 1.00x the x buttons are level with the fields too.
4. **Animator Parameters.** In the Animator, click **Params**: the ":" handle, a Trigger's "-" and the **x** are level with the row's
   fields (at 1.00x too).
5. **Timeline and Items open bigger.** With the editor window large (1920 x 1080), open **View > Editors & Tools > Timeline** and
   **Items, Loot & Recipes** the first time (a window you already opened keeps its saved size): at 150% they open half again as big
   (never bigger than the editor's window). At 1.00x they open at the old size.

For screenshots (developer settings): `OKAY_UI_ANIMGRAPH=demo` (Animator), `OKAY_UI_BT=1 OKAY_UI_BTGUARD=1` (Behavior Tree, add
`OKAY_UI_BTTAB=1` for the Blackboard), `OKAY_UI_DIALOGUE=1`, `OKAY_UI_PANEL=Timeline` (the Timeline at its first size).

**Checked:** `editor_layout` (new: Frame All clear of the minimap, the help line fit, the decimals that fit), `okayui_hierarchy` (the
OkayUI-screen Hierarchy at a UI scale; every golden unchanged) and the other `okayui_*` tests built on the branch. Before / after
screenshots on Linux (Xvfb, OpenGL on Mesa) at 100% and 150%, in 1280 x 800 and 1920 x 1080.
**Not checked:** Windows, a real GPU, a real 150% display; Items, Loot & Recipes at its first size was not photographed. The menu paths
were read from the code, not clicked on a release. **Still open:** the Visual Script canvas does not grow with the UI scale (audit item 62).
