---
id: editor-ui-6
row: | editor-ui-6 | Editor at 150%: Project dialogs, "field plus button" rows, colour swatches and the Timeline grow with the UI scale; the Timeline's track names line up with their rows | Editor: Edit > Appearance > UI scale 1.50x, then the Project panel, the Inspector and View > Timeline | editor_layout, okayui_port_project and okayui_port_project2 on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 6: the last fixed sizes, and a Timeline that lines up

Owner request (2026-12-06): the editor should feel roomy at every UI scale, never cramped. Round 6 finishes the sizes that still stayed
at 100% when **Edit > Appearance > UI scale** is 1.25x or 1.50x (`docs/editor/editor_ui_audit.md`, batch 6). At **1.00x almost nothing moves**
(checked with before / after pictures): the Timeline's track list now lines up with its grid, and a box with a small button after it
now stops before the button at every scale (before, the box ran under it).

**Try it** (editor, `Tools\OkayEngine.exe`, any project). Set **Edit > Appearance > UI scale** to **1.50x**.

1. **Project panel dialogs.** In the **Project** panel right-click a file and pick **Delete**: the question box, its list of what uses
   the file and its **Delete** / **Cancel** buttons are half as big again as at 1.00x, so the bigger text fits. The same for **Rename**
   and **New ...** (the name box), **Move to...** (the folder list), **Used by / Uses**, **Broken references** and **Properties** (its
   label column). Press **Cancel** each time.
2. **A field with a button after it.** Select any object, **Add Part** > **Character Brain**
   (Behavior Tree Runner). In the Inspector the **Tree** box leaves room for its **...** button, which is now whole at 1.50x (it was cut
   at the panel's edge). **Open in Behavior Tree window** and **Guard sample** go on two lines when the panel is too narrow for both.
   The same rule holds for the other "box plus a small button" rows (Dialogue prerequisites, script fields, the Animation time slider,
   the Scripting Reference filter, the AI key box, plugin fields).
3. **Reset row.** Select a cube: under **Position / Rotation / Scale** the three **Reset** buttons fill the row; when the Inspector is
   too narrow for them and the **Uniform** box, **Uniform** goes on the next line instead of running past the edge.
4. **Swatches.** A camera's background colour buttons, a text part's colour buttons, the colour dots in the 3D Look's **Material library** list and the Navigation window's
   area colours are as big as the text next to them.
5. **Timeline.** Open **View > Timeline** and open `examples/cutscene/intro.okayseq` (or add a few tracks with **+ Add Track**).
   Each track's name in the left list sits in the same band as its row in the grid (the same faint line under both, the same light
   stripe on every second row), at 1.00x, 1.25x and 1.50x. The **Tracks** heading is a band as tall as the time ruler. The **+** and
   **x** buttons sit at the row's right end and are whole. At 1.50x in a small window the track list and the settings column on the
   right give up some width so the grid keeps about a third of the window.
6. Back to **1.00x**: everything is where it was, apart from the Timeline's list (which now lines up) and the "box plus button" rows
   (the box ends before its button).

**Checked:** `okayui_calls` (new: a box after a "to the edge less 60 px" width stops 60 px before the edge), `editor_layout` (new: the "edge less a room" rule, the list row that lines up with a grid row, the Timeline's column fit),
`okayui_port_project` and `okayui_port_project2` (they now link the editor's size helper; the golden pictures at 100% are unchanged;
new: the Delete button is 50% wider at 150% and the same again at 100%), the other `okayui_*` tests listed in the audit; before / after
screenshots of the editor on Linux (Xvfb, OpenGL on Mesa) at 100% and 150%. **Not checked:** Windows, a real GPU, a real 150% display.
