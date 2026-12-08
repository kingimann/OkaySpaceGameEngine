---
id: editor-ui-14
row: | editor-ui-14 | Editor at 150%: Frame All on the Animator, Behavior Tree and Dialogue graphs never draws the nodes smaller than at 100% (it keeps the selected or entry node in view instead), the Animator's arrow labels show whenever they are readable, and the three graph windows open bigger | Editor: Edit > Appearance > UI scale 1.50x; Animator with a state machine, Behavior Tree, Dialogue; press Frame | editor_layout and every okayui_* test on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 14: graphs that stay readable at 150%

Owner request (2026-12-06): the editor should feel roomy at every UI scale, never cramped. Round 13 drew the Animator, Behavior Tree
and Dialogue graphs half again as big at 150%, but in a small window **Frame** then zoomed so far out that the nodes were smaller than
before (the Animator's sample graph at 48%, the Guard tree at 25%). Round 14 fixes that (`docs/editor/editor_ui_audit.md`, batch 14,
items 55 to 57). **At 1.00x nothing moves.**

**The rule.** Frame never draws the graph smaller on screen than Frame at 100% would in the same window. If the whole graph does not
fit at that size, the view keeps the selected node in view (nothing selected: the entry state, the tree's root, the dialogue's start
node) and you pan (middle or right drag, or Space + drag) or zoom out with the wheel to see the rest.

**Try it.** Use the editor (`Tools\OkayEngine.exe`) with **Edit > Appearance > UI scale** at **1.50x** and the editor window about
1280 x 800, unless a step says otherwise.

1. **Animator.** Select an object with an Animator state machine and open **View > Editors & Tools > Animator**, then press **Frame**
   (or F). The zoom in the canvas's corner reads about 70% for a small graph (it read about 48% before) and the state boxes are as big
   as at 100% or bigger, with their arrow labels. If the graph is too wide, its ends are cut and the entry state (or the state you
   selected) is in view: drag with the middle mouse button to see the rest.
2. **Arrow labels.** In the Animator, zoom out with the wheel. At 150% the arrow labels stay until about 37% (before, they hid below
   55% although they were still big enough to read). At 1.00x they hide below 55% as before.
3. **Behavior Tree.** Open a behavior tree (**View > Editors & Tools > Behavior Tree**) and press **Frame**: the cards are readable
   (about 40% shown instead of 25%) and the root (or the node you selected) is in view; pan down for the rest of a tall tree.
4. **Dialogue.** Open a dialogue (**View > Editors & Tools > Dialogue**) and press **Frame**: the same rule; the start node (or the
   selected node) stays in view.
5. **Windows that open bigger.** With the editor window large (1920 x 1080), open the Behavior Tree, the Dialogue editor or the Animator the first time (a window you already opened keeps the size it was saved with): at 150% it opens half again as big (never
   bigger than the editor's window), so its canvas is not squeezed by the wider side panel. At 1.00x it opens at the old size.

For screenshots (developer settings): `OKAY_UI_ANIMGRAPH=demo` gives the selected object a sample Animator graph and opens the Animator;
`OKAY_UI_BT=1 OKAY_UI_BTGUARD=1` opens the Behavior Tree on the Guard tree; `OKAY_UI_DIALOGUE=1` opens Dialogue;
`OKAY_UI_PANEL="Behavior Tree"` opens it at its first-use size.

**Checked:** `editor_layout` (new: Frame All's floor, anchor and 100% sameness; the label rule; the first-use window size), every
`okayui_*` test. Before / after screenshots on Linux (Xvfb, OpenGL on Mesa) at 100% and 150%, in 1280 x 800 and 1920 x 1080.
**Not checked:** Windows, a real GPU, a real 150% display. The menu paths were read from the code, not clicked on a release; step 5 needs a window that was never opened before (its size is saved). **Still open:** Frame still frames under the minimap, which can cover the corner of a node; the
OkayUI-screen Hierarchy (audit item 8).
