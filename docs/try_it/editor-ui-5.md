---
id: editor-ui-5
row: | editor-ui-5 | Editor: one roomy, seamless look (tab strips, Inspector, Hierarchy, Scene toolbar); the Density choice is gone | Editor: open any project, select an object | editor_layout, okayui_dock and okayui_widgets on the branch; screenshots on Linux (Xvfb); not opened on Windows |
---
## Editor UI, round 5: room to breathe, one calm surface

Owner request (2026-12-06): the editor felt cramped and boxy; "everything should blend in and be seamless", then "remove compact and
comfortable". There is now **one** look, roomier than before, at every UI scale. The colours are the same; the spacing, the edges and
the headers changed. The **Density** row is no longer in the editor's **Edit > Appearance** (an old saved value is ignored; the
launcher's own Settings page still has it).

**Try it** (editor, `Tools\OkayEngine.exe`, any project). Make a cube (**GameObject > 3D Object > Cube**) and select it; if it has
no **Collision Box**, add one with **Add Part**, so the Inspector shows a few parts. Then **View > Layout > Reset Layout**.

1. **Tab strips** (Hierarchy, Scene / Game, Inspector, Console / Project): the strip is taller (40 px at 100%), each tab has more
   room round its icon and name (a narrower close box keeps four whole names in the bottom strip at 100%; when a strip is short of room the gaps and the room after each name go first, before any name is dropped to its icon; the chosen tab always keeps its name), and there is a small gap between tabs. The chosen tab is the panel's own colour and runs straight into
   the panel under it: no line under the strip and no outline round any panel.
2. **Between panels:** a soft dark groove instead of a bright line. Hover it: it lights up in the accent colour, and dragging it still
   resizes the panels.
3. **Inspector, top:** the object's name, Tag, Layer, Static, Lock and **Save as Prefab** sit on the panel itself, with no box round them.
4. **Inspector, parts:** **Position, Rotation & Size**, **3D Look** and **Collision Box** are quiet rows (arrow, on/off box, icon, name,
   "..." menu), with no purple bar behind them and one faint line between two parts. Rows are taller (34 px at 100%) with 10 px between
   them; the labels sit in one column on the left (never wider than 170 px) and the boxes fill the rest. The X / Y / Z boxes and the
   colour boxes have a clear gap between them.
5. **Reset row:** **Reset Pos**, **Reset Rot** and **Reset Scale** are three equal buttons on one row, with the **Uniform** box at
   its right end.
6. **Add Part** is a full-width button with space above it; **Delete GameObject** further down is soft red text with no red box (it
   still asks first). **Advanced (all settings)** rows are in the dimmer text colour.
7. **Hierarchy:** rows are taller (32 px at 100%) and sit close together; the selected row is a soft tint with a thin accent mark,
   not a hard purple bar. When the panel is narrow (for example 150% in a small window) the eye column is hidden so names keep their
   room (a locked object still shows its padlock; right-click an object for Hide and Lock), and a search box too narrow for its
   "Search" hint shows only the magnifier (hover it for the hint).
8. **Scene toolbar:** flat buttons in soft groups (**3D / UI**, then **Move Rotate Scale IK**, then **Global Snap**, then **Frame**); the
   chosen tool is a soft accent tint. Hover a button for its name, as before.
9. **Edit > Appearance > UI scale 1.50x:** all of this grows with the text (strips, rows, gaps, the label column). Back to 1.00x for
   the normal size. **Edit > Appearance** has no Density row any more.

**Checked:** `editor_layout`, `okayui_dock` (new: tab gap, strip inset, seamless look) and `okayui_widgets` (new: a frame-tall tree row);
before / after screenshots of the editor on Linux (Xvfb, OpenGL on Mesa) at 100% and 150%. **Not checked:** Windows, a real GPU.
