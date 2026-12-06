---
id: editor-ui-1
row: | editor-ui-1 | Editor at 125% and 150%: Hierarchy marks, Inspector toggles, default layout, Add Part browser | Editor: Edit > Appearance > UI scale (or a 125% / 150% Windows display) | editor_layout tested on the branch; not opened on Windows |
---
## Editor UI, batch 1: the editor at 125% and 150%

From the editor UI audit (`docs/editor/editor_ui_audit.md`). Everything here is about the same at 100%. It shows at a bigger UI
scale: a Windows display set to 125% or 150%, or Edit > Appearance > UI scale.

**Try it** (editor, `Tools\OkayEngine.exe`):

1. Set the UI scale to 150%: **Edit > Appearance**, drag **UI scale** to **1.50x** and let go (or set Windows' display scale to 150%
   and restart the editor). Then **View > Layout > Reset Layout** (also in the Layout drop-down at the top right).
2. **Console at the bottom:** the bottom row is taller than before. Under the Console's search and tool rows you see a few log lines.
   (At 150% in a 1280 x 800 window there used to be none.)
3. **Hierarchy:** open `examples\physics\physics_playground.okayscene`. Look at the right end of the rows. The eye, the padlock (hover
   a row to see it), the letters (S, L, R, C ...) and the red or amber problem dot are as big as the names, not small. Clicking the eye
   hides the object, and clicking the padlock's spot locks it, at the new size. A 3D object with a collider now shows the **C**
   letter (it only showed for 2D colliders before).
4. **Inspector:** select any object. At the top, **Lock Inspector** and **Technical names** both show their full text: side by side
   when the panel is wide enough, else one under the other. (At 150% the second one used to read "Show technic...".)
5. **+ Add Part** (at the bottom of the Inspector): the browser is bigger at 150%. The group names on the left ("Items, Stats &
   Quests") are not cut, and the numbers beside them are right-aligned.
6. Set the UI scale back to 100%: everything looks as it did before this change.

**Checked:** `editor_layout` (551 checks) covers the sizes of the Hierarchy marks at 100%, 125%, 150% and 200% (each stays in its own
click zone) and the Default layout's bottom row. The drawing code was compile-checked, not run. **Not checked:** the running editor
(not built on this machine) and Windows.
